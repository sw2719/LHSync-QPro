[English](/README.md) | 한국어

# LHSync QPro
LHSync QPro는 [LHSync](https://github.com/LHSync/LHSync)의 포크입니다.

이 포크는 다른 헤드셋과의 호환성을 유지하면서, Quest Pro를 위한 드라이버 쪽 개선과 Magisk 모듈 개선을 주 목표로 합니다.

LHSync QPro는 뚝트 없이 Lighthouse로 추적되는 트래커와 컨트롤러를 카메라로 추적되는 헤드셋의 추적 공간으로 옮겨 줍니다.
헤드셋에서 실행되는 프로그램(헤드셋 파트)이 추적 카메라에서 보이는 빛을 보내면,
PC의 SteamVR 드라이버가 베이스 스테이션을 찾아 Lighthouse 공간을 헤드셋에 정렬합니다.

![LHSync QPro의 상태 탭: 고정됨, 베이스 스테이션 2대 보임](docs/app_ko.png)

## 설치

### Windows

1. SteamVR을 종료한 상태에서 `LHSync-QPro-Setup.exe`를 실행합니다. 관리자 권한 없이
   `%LOCALAPPDATA%\Programs\LHSync-QPro`에 설치되고, 드라이버가 SteamVR에 등록됩니다.
2. 앱의 **모듈** 탭에서 헤드셋에 헤드셋 파트를 설치합니다.
3. SteamVR을 시작하고 베이스 스테이션을 하나씩 바라봅니다.

### Linux

1. `LHSync-x86_64.AppImage`를 실행합니다.
2. **모듈** 탭에서 **SteamVR 드라이버**를 설치하거나, **WiVRn과 Monado로 실행**을 켭니다
   ([Monado와 WiVRn](#monado와-wivrn)). 두 항목은 SteamVR을 한 번 실행한 뒤, 또는 WiVRn이나 Monado가
   현재 OpenXR 런타임일 때 나타납니다.
3. 같은 탭에서 헤드셋에 헤드셋 파트를 설치합니다.

업데이트하려면 새 AppImage를 실행하고 **모듈** 탭에서 **업데이트**를 누릅니다.

### Steam Frame: 설치 스크립트

헤드셋의 터미널에서, 헤드셋 사용자로 실행합니다:

```sh
curl -fsSL https://github.com/LHSync/LHSync/releases/latest/download/LHSync-frame-install.sh | bash
```

릴리스의 `LHSync-frame-installer.flatpak`도 똑같은 작업을 수행합니다. 모듈 탭의 **업데이트**는 연결된 Steam Frame에
최신 릴리스를 설치합니다. 헤드셋의 SteamVR은 재시작시 새 모듈을 불러옵니다.

## 요구 사항

- Windows 10 또는 11(x64), 또는 Linux(x86_64). SteamVR을 한 번 실행한 적이 있어야 하며, Monado나 WiVRn을 쓸 때는 SteamVR이 설치되어 있어야 합니다.
- 아래 목록의 헤드셋. Quest: Magisk, 그리고 설치를 위한 USB 또는 네트워크 adb
- PC와 헤드셋이 같은 네트워크에 존재
- 베이스 스테이션 2대 이상

## 지원

- **헤드셋:** Steam Frame, Quest Pro, Quest 3, Quest 3S, Quest 2
- **PC:** Windows의 SteamVR; Linux의 SteamVR, Monado, WiVRn
- **베이스 스테이션:** 2.0, 1.0, 또는 OpenHouse 공간

Lighthouse 헤드셋은 지원하지 않습니다. 해당 헤드셋을 감지하면 LHSync QPro가 종료됩니다.

## Monado와 WiVRn

LHSync QPro는 베이스 스테이션 드라이버와 함께 시작하고, VR 런타임이 사라지고 30초 뒤에 종료됩니다. 한 번만 설정하면 됩니다:

1. SteamVR을 설치합니다. 실행할 필요는 없습니다.
2. LHSync에서 **WiVRn과 Monado로 실행**을 켭니다.
3. 로그아웃 후 다시 로그인합니다. 세션은 로그인할 때 `STEAMVR_PATH`를 읽습니다.
4. WiVRn에서 SteamVR Lighthouse 드라이버를 켭니다.

WiVRn과 Monado는 모두 SteamVR 폴더, 또는 `STEAMVR_PATH`에 지정된 폴더에서 베이스 스테이션 드라이버를 불러옵니다. LHSync는
`STEAMVR_PATH`를 자신의 폴더인 `~/.local/share/LHSync/steamvr`로 설정합니다. 그 안의 파일은 베이스 스테이션 드라이버를
제외하고 모두 SteamVR로 연결됩니다. LHSync의 베이스 스테이션 드라이버 파일은 LHSync를 시작한 다음, 설치된 드라이버를 불러옵니다.
SteamVR 자체의 파일은 바뀌지 않습니다.

LHSync를 직접 삭제하기 전에 이 설정을 끄세요. WiVRn의 Flatpak은 SteamVR Lighthouse를 지원하지 않습니다.

두 가지 베이스 스테이션 드라이버를 모두 쓸 수 있습니다:

- **Valve의 드라이버**는 Valve의 수신기가 필요합니다. LHSync의 드라이버 파일이 각 기기가 어느 수신기에 연결되어 있는지
  기록합니다. 기기 보정 정보는 SteamVR의 설정 폴더에서 가져옵니다.
- **openhouse**는 로컬 텔레메트리(`LH_TELEMETRY_PORT`, 36840)로 각 기기의 수신기를 알려 줍니다. 보정 정보는 SteamVR의
  설정 폴더, 또는 `lhtool configs`가 저장하는 `~/.config/lh/preinit/<serial>.json`에서 가져옵니다. 보정 정보가 없어도
  정렬은 되지만, 가속도계로 수평을 맞출 수는 없습니다.

## 상태

| 상태 | 할 일, 의미 |
|---|---|
| **헤드셋을 찾는 중** | 헤드셋을 아직 찾지 못했습니다. 헤드셋을 깨우고, PC와 헤드셋을 같은 네트워크에 두세요. |
| **카메라 프레임 없음** | 카메라 프레임이 없습니다. 대개 헤드셋이 절전 상태입니다. 헤드셋을 착용하세요. |
| **베이스 스테이션 없음** | 베이스 스테이션과 컨트롤러나 트래커를 켜세요. |
| **베이스 스테이션 배치 중** | openhouse가 베이스 스테이션을 배치하고 있습니다. 컨트롤러를 들고 방 안을 움직이세요. |
| **베이스 스테이션을 찾는 중** | 카메라로 베이스 스테이션을 찾고 있습니다. 베이스 스테이션을 하나씩 바라보며 움직이세요. |
| **정렬됨** | Lighthouse 기기가 헤드셋의 추적 공간에 정렬되었습니다. |
| **고정됨** | 현재 정렬이 확인되었으며, 플레이 공간이 바뀔 때까지 유지됩니다. |

**다시 정렬**은 현재 정렬을 지우고 다시 찾습니다. 상태 탭의 **보고서 저장**은 최근 10분 기록, 로그, 설정을
zip 파일로 `%LOCALAPPDATA%\LHSync\reports`(Linux: `~/.local/share/LHSync/reports`)에 저장합니다.

## 컨트롤러 중계

기본값은 꺼짐입니다. Steam Frame에서, 손 정보를 보내는 PC의 Lighthouse 컨트롤러(Index 컨트롤러)를 헤드셋의 SteamVR에
보여 줍니다. 컨트롤러로 헤드셋의 대시보드를 가리키고, 클릭하고, 스크롤하고, 시스템 버튼으로 대시보드를 열 수 있습니다.

1. **설정** 탭에서 **헤드셋 대시보드에서 Lighthouse 컨트롤러 사용**을 켭니다. 이 항목은 이 버전의 헤드셋 파트가 설치된
   Steam Frame이 연결되어 있을 때 나타납니다.
2. **모듈** 탭에서 **SSH로 설치**를 실행합니다. 이 PC의 중계 키가 헤드셋에 저장됩니다.
3. PC에서 SteamVR을 다시 시작합니다.

헤드셋은 자신이 가진 중계 키의 PC에서만 컨트롤러를 받습니다. 통신은 암호화되지 않습니다. 키는
`~/.local/share/lhsync/relay.key`를 삭제하거나 헤드셋 파트를 제거할 때까지 헤드셋에 남습니다.

## 네트워크

LHSync QPro는 로컬 네트워크에서 UDP 47281(검색)과 TCP 47280(연결)을 사용하고, 시작할 때마다 GitHub에서 업데이트를 한 번
확인합니다(설정에서 끌 수 있음). Steam Frame의 헤드셋 파트는 **업데이트**를 누를 때만 GitHub에 접속합니다. 텔레메트리는
보내지 않습니다.

## 제거

Windows: 설치된 앱에서 `LHSync-QPro`를 제거합니다. Linux: **모듈** 탭에서 SteamVR 드라이버를 제거하고
**WiVRn과 Monado로 실행**을 끈 다음, AppImage를 삭제합니다. Quest: Magisk에서 `lhsync` 모듈을 제거합니다.
Steam Frame: `sh ~/.local/share/lhsync/uninstall.sh`를 실행합니다.

## 빌드

[docs/building.md](docs/building.md). 헤드셋 파트 빌드: [docs/headset-part.md](docs/headset-part.md).

## 라이선스

MIT, Copyright 2026 CreoleVR, sw2719: [LICENSE](LICENSE). 서드파티 구성 요소: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
