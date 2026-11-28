# Loopback Mixer (VST3, Windows)

Ableton Live용 오디오 이펙트 플러그인. 양방향으로 동작합니다.

| 방향 | 하는 일 |
|---|---|
| **Capture** (출력 장치 → 트랙) | 선택한 Windows 출력 장치에서 재생 중인 소리(WASAPI 루프백)를 트랙 입력과 섞어서 내보냄 |
| **Send** (트랙 → 출력 장치) | 트랙에 들어온 입력을 선택한 다른 출력 장치로도 재생 (트랙 출력은 그대로) |

## 설치

1. [Releases](https://github.com/kimgeon1104/loopback-mixer/releases)에서 `LoopbackMixer-vX.Y.Z-win64-vst3.zip` 다운로드
2. 압축을 풀어 `Loopback Mixer.vst3` 폴더를 `C:\Program Files\Common Files\VST3\` 에 복사 (관리자 권한 필요)
3. Live → 설정 → Plug-Ins → **Rescan** → 오디오 이펙트로 트랙에 추가

Windows 10/11 64-bit 전용 (WASAPI 사용).

## 컨트롤

- **Capture device** – 캡처할 출력 장치 (기본값: Windows 기본 출력)
- **External** – 캡처한 소리 볼륨 / **External on** – 캡처 믹스 on/off
- **Track Input** – 트랙 원래 입력 볼륨 (-inf로 내리면 트랙 출력에서 원음 제거)
- **Buffer** – 장치 간 버퍼(ms). 끊김(dropouts)이 늘면 올리고, 지연을 줄이려면 내림
- **Send device** – Off / Windows 기본 출력 / 장치 선택
- **Send** – 외부로 보내는 볼륨

장치 선택과 노브 값은 Live 세트에 저장됩니다.

## 주의

- **피드백:** Live가 재생하는 장치를 Capture로 고르면 Live 출력이 다시 들어와 무한히 쌓입니다.
  Capture와 Send를 같은 장치로 고르는 것도 같은 문제를 만듭니다 (UI에 빨간 경고 표시).
- 루프백은 그 장치에서 *아무것도 재생되지 않으면* 데이터가 오지 않습니다. 이때는 "waiting for sound..."가 표시되고 무음 처리됩니다.
- 장치마다 클럭이 달라 리샘플링 + 미세 속도 보정(최대 ±0.2%)으로 맞춥니다. 지연은 대략 Buffer 값 + 10~20 ms.
- Live의 오디오 장치가 ASIO 독점 모드일 때 같은 인터페이스는 Windows 장치 목록에 안 보일 수 있습니다.

## 빌드

필요: Visual Studio 2022 C++ Build Tools, Windows SDK, CMake, Ninja.

```
git clone --recursive https://github.com/kimgeon1104/loopback-mixer.git
cd loopback-mixer
vcvars64.bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl
cmake --build build
```

결과물: `build/LoopbackMixer_artefacts/Release/VST3/Loopback Mixer.vst3`
→ `C:\Program Files\Common Files\VST3\` 에 복사 후 Live에서 플러그인 재스캔.

`build/LoopbackMixerTest_artefacts/Release/LoopbackMixerTest.exe` 는 DAW 없이 실제 장치로
Capture/Send 경로를 검증합니다 (기본 출력 장치로 작은 테스트 톤이 몇 초간 재생됨).

## 라이선스

AGPL-3.0 ([LICENSE](LICENSE)). [JUCE](https://juce.com) 8 (AGPLv3)를 서브모듈로 사용합니다.

