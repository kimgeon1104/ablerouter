# Ablerouter (VST3, Windows)

Ableton Live용 오디오 이펙트 플러그인. 양방향으로 동작합니다.

| 방향 | 하는 일 |
|---|---|
| **Capture** (장치 → 트랙) | 선택한 Windows **출력 장치**에서 재생 중인 소리(WASAPI 루프백) 또는 **입력(녹음) 장치**의 소리를 트랙 입력과 섞어서 내보냄 |
| **Send** (트랙 → 출력 장치) | 이 트랙의 **최종 믹스**(TRACK + CAPTURE + TRK FROM)를 선택한 출력 장치로도 재생 (트랙 출력은 그대로) |
| **Tracks FROM** (트랙들 → 이 트랙) | 다른 트랙에 꽂힌 Ablerouter들의 입력을 **여러 개** 골라 이 트랙에 섞음 |
| **Tracks TO** (이 트랙 → 트랙들) | 이 트랙의 **최종 믹스**를 다른 트랙의 Ablerouter **여러 개**로 보냄 |

## 설치

1. [Releases](https://github.com/kimgeon1104/ablerouter/releases)에서 `Ablerouter-vX.Y.Z-win64-vst3.zip` 다운로드
2. 압축을 풀어 `Ablerouter.vst3` 폴더를 `C:\Program Files\Common Files\VST3\` 에 복사 (관리자 권한 필요)
3. Live → 설정 → Plug-Ins → **Rescan** → 오디오 이펙트로 트랙에 추가

Windows 10/11 64-bit 전용 (WASAPI 사용).

## 컨트롤

플러그인 창(Live 장치 제목줄의 렌치 아이콘)에서:

- **CAPTURE 장치** – Off / 출력 장치(재생 중인 소리) / 입력 장치(녹음되는 소리)
- **CAPTURE ON/OFF** – 캡처한 소리를 트랙에 섞을지 (장치는 열어 둔 채로 즉시 전환)
- **SEND 장치** – Off / 출력 장치 / **SEND ON/OFF** – 외부로 보낼지
- **TRACKS** – 같은 Live 세트 안의 다른 Ablerouter 목록
  - **FROM** 목록에서 체크한 트랙들의 소리를 받아 이 트랙에 섞음 / **TO** 목록에서 체크한 트랙들로 이 트랙의 최종 믹스를 보냄
  - 믹스가 그대로 전달되므로 A → B → C처럼 이어서 모을 수 있습니다. 대신 고리(A → B → A)를 만드는 연결은
    **자동으로 막히고** 빨간색 `(blocked: would make a loop)`로 표시됩니다. 먼저 만든 연결이 유지되고 나중 연결이 막힙니다.
  - 한쪽에서만 체크하면 됩니다 (A의 TO에 B를 체크 = B의 FROM에 A를 체크). 상대가 만든 연결은 회색으로 표시
  - **This plugin's name** – 다른 트랙에 보이는 이름. 비우면 Live 트랙 이름(Live가 알려주는 경우) 또는 `Ablerouter N`
- **믹서** – TRACK(원래 입력), CAPTURE(캡처한 소리), TRK FROM(받은 트랙들), SEND(장치로 보내는 소리),
  TRK TO(트랙들로 보내는 소리), OUTPUT 미터와 각 레벨 노브
  - SEND와 TRK TO는 OUTPUT과 같은 최종 믹스에 각자의 레벨을 곱한 값입니다
  - TRACK을 -inf로 내리면 트랙 출력에서 원음 제거
- **BUFFER** – 장치 간 버퍼(ms). 끊김(dropouts)이 늘면 올리고, 지연을 줄이려면 내림

장치 선택과 노브/버튼 값은 Live 세트에 저장됩니다.

### Live 장치 패널에 노브 띄우기

Live는 VST3 플러그인의 자체 화면(미터 등)을 장치 패널 안에 그릴 수 없습니다. 대신 파라미터를 패널에 올릴 수 있습니다:
장치 제목줄을 펼친 뒤 **Configure** 를 켜고, 플러그인 창에서 원하는 노브/버튼(Track Level, Capture On, Capture Level,
Send On, Send Level, Tracks In/Out On·Level, Buffer)을 한 번씩 움직이면 패널에 추가됩니다. 이 파라미터들은 자동화도 됩니다.

## 주의

- **피드백:** Live가 재생하는 장치를 Capture로 고르면 Live 출력이 다시 들어와 무한히 쌓입니다.
  Capture와 Send를 같은 장치로 고르면, 피드백을 막기 위해 **Send에서는 캡처한 소리를 빼고** 보냅니다 (UI에 안내 표시).
- 루프백은 그 장치에서 *아무것도 재생되지 않으면* 데이터가 오지 않습니다. 이때는 "waiting for sound..."가 표시되고 무음 처리됩니다.
- **트랙 간 라우팅 지연:** Live는 트랙을 여러 스레드에서 순서 없이 처리하므로, 받은 트랙 소리는 1~2 오디오 블록
  (512 샘플이면 약 10~20 ms) 늦게 들어오며 Live의 지연 보정(PDC)이 적용되지 않습니다.
  보내는 트랙이 비활성/Freeze 상태면 그 트랙 소리는 무음 처리됩니다. 고리를 만드는 연결은 자동으로 막힙니다.
- **VB-Matrix VAIO** 출력 장치(`VBMatrix In N`)는 루프백으로 무음만 돌려줍니다 (드라이버 특성). 대신 입력 장치
  `VBMatrix Out N` 을 Capture로 고르고, Matrix에서 원하는 소스를 그 VAIO 출력으로 라우팅하세요.
  상태 줄의 `source` 레벨이 계속 `silent`이면 화면에 안내가 뜹니다.
- 장치마다 클럭이 달라 리샘플링 + 미세 속도 보정(최대 ±0.2%)으로 맞춥니다. 지연은 대략 Buffer 값 + 10~20 ms.
- Live의 오디오 장치가 ASIO 독점 모드일 때 같은 인터페이스는 Windows 장치 목록에 안 보일 수 있습니다.

## 빌드

필요: Visual Studio 2022 C++ Build Tools, Windows SDK, CMake, Ninja.

```
git clone --recursive https://github.com/kimgeon1104/ablerouter.git
cd ablerouter
vcvars64.bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl
cmake --build build
```

결과물: `build/Ablerouter_artefacts/Release/VST3/Ablerouter.vst3`
→ `C:\Program Files\Common Files\VST3\` 에 복사 후 Live에서 플러그인 재스캔.

`build/AblerouterTest_artefacts/Release/AblerouterTest.exe` 는 DAW 없이 플러그인 여러 개의 트랙 라우팅을 검증합니다.
실제 장치 테스트(Capture/Send)는 테스트 톤을 재생하므로 `--devices "<출력 장치 이름>"` 을 줄 때만 실행됩니다 —
아무도 듣지 않는 장치를 Windows 기본 출력으로 둔 상태에서 쓰세요. 그 밖에 `--probe`, `--cpu`, `--bench-plugin`, `--snapshot` 모드가 있습니다.

## 라이선스

AGPL-3.0 ([LICENSE](LICENSE)). [JUCE](https://juce.com) 8 (AGPLv3)를 서브모듈로 사용합니다.

