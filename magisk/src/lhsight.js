'use strict';
// lhsight: stream bright spots from the side tracking cameras (see lhsight.c), and when the PC asks, faint dots from the
// front ones (front.c). Runs inside the sensors HAL; reads only. Lines go to stdout via console.log:  F ... (frames)
// G ... (front cameras' short frames)  T ... (heartbeat)
// QuestLHSync: lhsyncd runs this with frida-inject while a PC listens, and stops it after (MAX_MS 0: no limit)
var MAX_MS = parseInt("@DUR@");
// The headset's global-shutter cameras from its calibration file, "id:width:height:scan,..." (lhsyncd fills it in).
// scan 1: read this one. lhsyncd picks the side cameras (OV7251, 640x480). The Quest Pro's front pair (OG01A,
// 1280x1024) shows a station only as a dot too faint for lhsight.c's search, which would also take three quarters of
// the scan time: scan 2 (asked for by the PC) searches them with front.c instead. The Quest 3 has the same four
// sensors. Left unfilled (a hand run): the Quest Pro's.
var CAMS_SPEC = "@CAMS@";
var CAMS = (CAMS_SPEC.charAt(0) === "@" ? "0:1280:1024:0,1:1280:1024:0,2:640:480:1,3:640:480:1" : CAMS_SPEC)
  .split(",").filter(function (e) { return e.length; }).map(function (e) {
    var f = e.split(":").map(function (v) { return parseInt(v, 10); });
    return { id: f[0], w: f[1], h: f[2], scan: f[3] === 1 ? 1 : f[3] === 2 ? 2 : 0 };
  }).filter(function (c) { return c.id >= 0 && c.id < 16 && c.w > 0 && c.h > 0; });
// scan 2: a front camera the PC asked for (lhsyncd's "O front 1"): its short frames go to front.c's compiled search
var SCAN = CAMS.filter(function (c) { return c.scan === 1; });
var FRONT = CAMS.filter(function (c) { return c.scan === 2; });
var MAXW = Math.max.apply(null, SCAN.map(function (c) { return c.w; }).concat([16]));
var MAXH = Math.max.apply(null, SCAN.map(function (c) { return c.h; }).concat([16]));
var l = Process.getModuleByName("libc.so"), g = function (n) { return l.getExportByName(n); };
var fopen = new NativeFunction(g("fopen"), "pointer", ["pointer", "pointer"]);
var fgets = new NativeFunction(g("fgets"), "pointer", ["pointer", "int", "pointer"]);
var fclose = new NativeFunction(g("fclose"), "int", ["pointer"]);
var usleep = new NativeFunction(g("usleep"), "int", ["uint"]);
var clock_gettime = new NativeFunction(g("clock_gettime"), "int", ["int", "pointer"]);
// Keep every Memory.alloc in a global: JS GC frees unreferenced allocations under the C code.
var stateBuf = Memory.alloc(16384);
var cm = new CModule(`@CSRC@`, { clock_gettime: g("clock_gettime"), memcpy: g("memcpy"), snprintf: g("snprintf"), S: stateBuf });
var F = function (n, r, a) { return new NativeFunction(cm[n], r, a); };
var add_slot = F("add_slot", "void", ["pointer", "int", "int", "int", "int"]);
var take_front = F("take_front", "int", ["pointer"]), slot_hash = F("slot_hash", "uint", ["int"]);
if (F("st_size", "int", [])() > 16384) console.log("E lhsight: its state outgrew the 16 KB it gets");
var set_bufs = F("set_bufs", "void", ["pointer", "pointer", "pointer", "pointer", "int"]);
var prime = F("prime", "void", []), poll = F("poll", "int", []), reset_slots = F("reset_slots", "void", []);
var drain = F("drain", "int", ["pointer", "int"]);
var n_drop = F("n_drop", "uint", []), scan_ns = F("scan_ns", "uint64", []), n_scan = F("n_scan", "uint", []);
var n_poll = F("n_poll", "uint", []), idle_us = F("idle_us", "int", []);
var scratchBuf = Memory.alloc(MAXW * MAXH), cellBuf = Memory.alloc((MAXW >> 4) * (MAXH >> 4) * 2);
var labBuf = Memory.alloc((MAXW >> 4) * (MAXH >> 4) * 4);
var outBuf = Memory.alloc(1 << 20), drainBuf = Memory.alloc(1 << 16), tsBuf = Memory.alloc(16);
set_bufs(scratchBuf, cellBuf, labBuf, outBuf, 64);
var PAGE = 4096;
function bufSize(c) { return Math.ceil(c.w * c.h / PAGE) * PAGE; }  // one 8-bit frame, whole pages

// front.c, built by build_module.py into a flat code image (no imports, globals or relocations): copied into fresh
// pages, made executable, written through patchCode (which also flushes the caches). Nothing to load from a file, and
// nothing left behind in the HAL but these pages.
var FRONT_IMG = "@FRONT_IMG@", FRONT_OFF = parseInt("@FRONT_OFF@", 10);
var FRONT_D = 60, FRONT_R = 4, FRONT_FLOOR = 100;  // front.c's test: see there
var FRONT_MAX = 128, FRONT_ROWS = 64;              // spots a frame; rows a slice (~0.4 ms of a 1024-row frame)
var front_scan = null, frontCode = null;
function b64bytes(s) {
  var A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/", T = {};
  for (var i = 0; i < 64; i++) T[A.charAt(i)] = i;
  var pad = s.endsWith("==") ? 2 : s.endsWith("=") ? 1 : 0, n = s.length / 4 * 3 - pad, out = new Uint8Array(n), o = 0;
  for (var j = 0; j < s.length; j += 4) {
    var v = (T[s.charAt(j)] << 18) | (T[s.charAt(j + 1)] << 12) | ((T[s.charAt(j + 2)] || 0) << 6) | (T[s.charAt(j + 3)] || 0);
    if (o < n) out[o++] = v >> 16 & 255;
    if (o < n) out[o++] = v >> 8 & 255;
    if (o < n) out[o++] = v & 255;
  }
  return out.buffer;
}
if (FRONT.length) {
  var ids = FRONT.map(function (c) { return c.id; }).join(",");
  if (FRONT_IMG.charAt(0) === "@") console.log("W front cameras " + ids + ": this lhsight.js has no compiled scan (a hand run?)");
  else {
    try {
      var img = b64bytes(FRONT_IMG), size = Math.ceil(img.byteLength / Process.pageSize) * Process.pageSize;
      frontCode = Memory.alloc(size);
      Memory.protect(frontCode, size, "r-x");
      Memory.patchCode(frontCode, img.byteLength, function (w) { w.writeByteArray(img); });
      front_scan = new NativeFunction(frontCode.add(FRONT_OFF), "int", ["pointer", "int", "int", "int", "int", "int", "int",
                                                                        "int", "pointer", "int", "int", "pointer"]);
      console.log("I front cameras " + ids + ": searched (" + img.byteLength + " bytes of compiled code)");
    } catch (e) {
      console.log("W front cameras " + ids + ": the compiled scan didn't load (" + e.message + ")");
    }
  }
}
var frontOut = Memory.alloc(FRONT_MAX * 5 * 4), frontFlag = Memory.alloc(4096), jobBuf = Memory.alloc(5 * 8);
var slotInfo = [], job = null;
var fstat = { frames: 0, us: 0, spots: 0, lost: 0 };

function discover() {
  reset_slots();
  slotInfo = [];
  job = null;
  var fp = fopen(Memory.allocUtf8String("/proc/self/maps"), Memory.allocUtf8String("r")), buf = Memory.alloc(512), all = [];
  while (!fgets(buf, 512, fp).isNull()) {
    var m = /^([0-9a-f]+)-([0-9a-f]+)\s+rw-s.*\/dmabuf(?::dmabuf(\d+))?/.exec(buf.readCString());
    if (!m) continue;
    var a = parseInt(m[1], 16), b = parseInt(m[2], 16);
    all.push({ a: a, size: b - a, id: m[3] === undefined ? -1 : parseInt(m[3], 10) });
  }
  fclose(fp);
  // Each camera has a ring of frame buffers. The HAL allocates the rings in turn, lowest camera id first: the dmabuf
  // names count up in that order. Their addresses usually run the other way, but not always (one Quest Pro boot had
  // two of camera 2's buffers mapped above the front cameras'), so addresses are only the fallback. Cameras of the
  // same size share the buffers of that size equally (the Quest Pro: 10 each).
  var sizes = {}, n = 0, got = [];
  CAMS.forEach(function (c) { (sizes[bufSize(c)] = sizes[bufSize(c)] || []).push(c); });
  Object.keys(sizes).forEach(function (sz) {
    var cams = sizes[sz].sort(function (x, y) { return x.id - y.id; });
    var regs = all.filter(function (r) { return r.size === +sz; });
    var ids = cams.map(function (c) { return c.id; }).join("+");
    if (!regs.length || regs.length % cams.length) {
      console.log("W cameras " + ids + " (" + cams[0].w + "x" + cams[0].h + "): " + regs.length + " buffers, not " +
                  cams.length + " equal rings");
      return;
    }
    var per = regs.length / cams.length, byName = regs.every(function (r) { return r.id >= 0; });
    if (byName) regs.sort(function (x, y) { return x.id - y.id; });
    else {
      console.log("W cameras " + ids + ": buffers not named in allocation order, mapping them by address");
      regs.sort(function (x, y) { return y.a - x.a; });
    }
    var used = function (c) { return c.scan === 1 || (c.scan === 2 && front_scan !== null); };
    regs.forEach(function (r, k) {
      var c = cams[Math.floor(k / per)];
      if (!used(c)) return;
      add_slot(ptr(r.a), c.w, c.h, c.id, c.scan);  // C's slot i is slotInfo[i]
      slotInfo.push({ p: ptr(r.a), w: c.w, h: c.h });
      n++;
    });
    cams.forEach(function (c) { if (used(c)) got.push(c.id + ":" + per); });
  });
  if (!n) {  // what the HAL has instead: what a new headset or OS build needs looked at
    var hist = {};
    all.forEach(function (r) { hist[r.size] = (hist[r.size] || 0) + 1; });
    console.log("W no camera buffers found; dmabuf sizes here: " + (Object.keys(hist).map(function (s) {
      return "0x" + (+s).toString(16) + "x" + hist[s];
    }).join(" ") || "none"));
  } else console.log("I cameras " + got.join(" "));
  prime();
  return n;
}
function mono_us() { clock_gettime(1, tsBuf); return tsBuf.readS64().toNumber() * 1e6 + Math.floor(tsBuf.add(8).readS64().toNumber() / 1000); }
var pending = "";
function flush() {
  for (;;) {
    var n = drain(drainBuf, 65536);
    if (n <= 0) break;
    pending += drainBuf.readUtf8String(n);
  }
  var cut = pending.lastIndexOf("\n");
  if (cut >= 0) { console.log(pending.slice(0, cut)); pending = pending.slice(cut + 1); }
}
// A front camera's short frame, a slice of rows at a time between polls, so the side cameras' frames are still found
// on time (a whole frame is ~7 ms). Read in place: a ring holds a frame for ~10 frames, and a slot that changed before
// the last slice is dropped. Then "G cam k t_us mean nspots [x y npx peak contrast]..." (x, y in pixels * 10): a line
// of its own, which drivers that didn't ask for it ignore. Returns true if it did some work.
function frontSlice() {
  if (!job) {
    if (!front_scan || !take_front(jobBuf)) return false;
    var si = jobBuf.readS64().toNumber();
    if (!slotInfo[si]) return false;
    job = { slot: si, s: slotInfo[si], cam: jobBuf.add(8).readS64().toNumber(), k: jobBuf.add(16).readS64().toNumber(),
            mean: jobBuf.add(24).readS64().toNumber(), t: jobBuf.add(32).readS64().toString(), y: 0, n: 0, us: 0,
            hash: slot_hash(si) };
  }
  var a = mono_us(), y1 = Math.min(job.s.h, job.y + FRONT_ROWS);
  job.n = front_scan(job.s.p, job.s.w, job.s.h, job.y, y1, FRONT_D, FRONT_R, FRONT_FLOOR, frontOut, job.n, FRONT_MAX, frontFlag);
  job.us += mono_us() - a;
  job.y = y1;
  if (job.y < job.s.h) return true;
  var j = job;
  job = null;
  if (slot_hash(j.slot) !== j.hash) { fstat.lost++; return true; }
  fstat.frames++; fstat.us += j.us; fstat.spots += j.n;
  var v = j.n ? new Int32Array(frontOut.readByteArray(j.n * 20)) : [], line = "G " + j.cam + " " + j.k + " " + j.t + " " + j.mean + " " + j.n;
  for (var q = 0; q < v.length; q++) line += " " + v[q];
  flush();  // the F lines before it go first
  console.log(line);
  return true;
}
console.log("I slots " + discover() + " max_ms " + MAX_MS);
var t0 = Date.now(), lastBeat = 0, faults = 0;
function step() {
  var budget = Date.now() + 20;
  while (Date.now() < budget) {
    try { poll(); } catch (e) { faults++; job = null; usleep(200000); console.log("W fault " + e.message + " -> " + discover() + " slots"); }
    var did = false;
    try { did = frontSlice(); } catch (e) { faults++; job = null; console.log("W front fault " + e.message); }
    if (!did) usleep(Math.max(1000, idle_us()));
  }
  flush();
  if (Date.now() - lastBeat >= 1000) {
    lastBeat = Date.now();
    var ns = n_scan();
    console.log("T " + mono_us() + " scans " + ns + " scan_us " + (scan_ns().valueOf() / 1e3 / Math.max(1, ns)).toFixed(0) + " drops " + n_drop() + " faults " + faults + " polls " + n_poll() +
                (front_scan ? " front " + fstat.frames + " front_us " + (fstat.us / Math.max(1, fstat.frames)).toFixed(0) +
                              " front_spots " + (fstat.spots / Math.max(1, fstat.frames)).toFixed(1) + " front_lost " + fstat.lost : ""));
  }
  if (!MAX_MS || Date.now() - t0 < MAX_MS) setImmediate(step);
  else console.log("I done");
}
setImmediate(step);
