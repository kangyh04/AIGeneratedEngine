# 오디오 (사용법)

miniaudio 위의 소리다. WAV·Ogg Vorbis 클립, 긴 소리의 스트리밍, 3D 소리(거리 감쇠, 좌우 패닝, 도플러), 효과음·배경음 두 그룹의 볼륨·음소거가 있다.

엔진 내부 구조는 [internals/audio.md](../internals/audio.md)에 있다.

## 쓰는 법

### 모듈

엔진 모듈이라 게임이 따로 넣지 않는다. 명령줄 `-audio=<이름>`으로 구현을 고른다(이름과 기본값은 `App.cpp`의 `c_audioModules`). 컴포넌트는 `Audio::AudioModule`로 그룹을 다룬다.

```cpp
Audio::AudioModule& audio = GetGameObject().GetLevel().GetWorld().GetModule<Audio::AudioModule>();
audio.SetGroupVolume(Audio::AudioGroup::Music, 0.5f);			// 선형 배율, 처음은 1
audio.SetGroupMuted(Audio::AudioGroup::Music, !audio.IsGroupMuted(Audio::AudioGroup::Music));
```

음소거한 그룹은 볼륨을 기억하고, 그 소스는 들리지 않은 채 계속 재생된다.

### AudioSource

| 속성 | 뜻 |
|---|---|
| `clip` | WAV·Ogg Vorbis 파일의 에셋 경로 |
| `music` | 배경음 그룹(끄면 효과음 그룹) |
| `stream` | 재생하면서 몇 초 앞을 디코드한다(배경음처럼 긴 소리). 끄면 `Start`에서 전부 디코드한다 |
| `playOnStart`, `loop` | 시작 때 재생, 반복 |
| `volume` | 선형 배율, 유한한 0 이상 |
| `pitch` | 속도·주파수 배율, 유한한 양수(2면 두 배 빠르고 높다) |
| `spatial` | 게임오브젝트 위치에서 들리는 3D 소리 |
| `minDistance`, `maxDistance`, `rolloff` | 3D 거리 감쇠(miniaudio inverse 모델, 식은 `Audio\AudioSource.h`) |
| `dopplerFactor` | 도플러 정도, 0이면 없음 |

```cpp
Audio::AudioSource* engine = car->AddComponent<Audio::AudioSource>();
engine->clip = "Sounds/engine.ogg";
engine->loop = true;
engine->playOnStart = true;
engine->spatial = true;
engine->minDistance = 2.0f;
```

- `Play`는 처음부터 재생하고, `Stop`은 멈추며, `IsPlaying`으로 상태를 본다.
- `music`·`stream`은 `Start`에서 읽는다. 다른 속성을 프레임 중에 바꾸면 그 프레임 끝부터 들린다.
- 클립은 `Start`에서 그 자리에서 읽는다(스트리밍이 아니면 디코드까지).

### AudioListener

듣는 위치다. 보통 카메라 게임오브젝트에 붙인다. 게임오브젝트의 −z가 앞, +y가 위다(카메라와 같다).

## 한도와 함정

- **리스너 수:** 활성 게임오브젝트의 켜진 리스너만 센다. 둘 이상이거나, 리스너 없이 3D 소스가 재생 중이면 모듈이 `EndUpdate`에서 `std::runtime_error`를 던진다.
- **비활성:** 비활성 게임오브젝트의 소리와 `enabled`를 끈 소스의 소리는 그 자리에 멈추고, 다시 활성이 되면 이어서 재생한다. 멈춘 동안 `IsPlaying`은 true다. 그동안의 `Play`·`Stop` 규칙은 `Audio\AudioSource.h`가 정본이다.
- **입력 오류:** 범위 밖 속성, `Scene::AssetFilePath`가 거부하는 경로, 읽거나 디코드할 수 없는 파일은 게임오브젝트 이름과 클립을 담은 `std::runtime_error`다.
- **형식:** WAV와 Ogg Vorbis만 받는다. FLAC·MP3는 꺼져 있다. 소리 파일은 신뢰하지 않는 입력이지만 디코더에 퍼징 수준의 보장은 없다.
- **도플러:** 속도는 모듈이 프레임마다 월드 위치 차이로 구한다. 첫 프레임과 다시 활성이 된 첫 프레임은 0이다. 순간이동이 음높이를 무한히 올리지 않도록 속력에 상한이 있다(`Audio\MiniaudioAudio.cpp`의 `c_maxSpeedShare`).
- **miniaudio 동작(받아들인 것):**
  - 피치를 바꾸는 리샘플러 때문에 소리가 1프레임 늦게 시작하고, 마지막 1프레임이 나오지 않는다.
  - 재생 중이거나 막 멈춘 소리의 `Play`는 믹서가 미리 읽은 한 주기 뒤에 처음부터 들린다.
  - 스트림의 처음 두 페이지 뒤에 나는 디코드 오류는 알려지지 않고, 소리가 일찍 끝난다.
- **장치:** 기본 오디오 모듈이 재생 장치를 열지 못하면 `-audio=null` 안내를 담은 예외로 끝난다. Null 모듈로 바꿔 실행하지 않는다.
- **Null 오디오:** `-audio=null`은 장치를 열지 않고 클립을 읽지도 재생하지도 않는다. 그룹 볼륨·음소거만 기억하고, 소스·리스너 규칙을 검사하지 않는다.

## 프레임 시점

- 소스·리스너는 `Start`에서 모듈에 들어가고 `OnDestroy`에서 빠진다.
- `EndUpdate`(갱신과 삭제 뒤)에서 그 프레임의 속성(볼륨·피치·반복·거리·도플러)을 소리에 넘기고, 3D 소스를 리스너 기준으로 놓는다.
- 반복 설정의 변경은 믹서가 미리 읽은 한 주기 뒤에 들린다.

## 데모

`TechDemo\AudioDemo.cpp`가 만든다.

- 스트리밍 배경음과 배경음 음소거 키(`c_musicMuteKey`)
- 카메라 뒤를 빠르게 오가는 도플러용 엔진 소리
- 물리 상자의 충돌음(`HitSound`, `ContactListener`)
- 여우의 발소리(`FootstepSound`): Fox 컨트롤러의 두 번째 레이어가 첫 레이어와 같은 블렌드 트리로 이벤트만 있는 클립(`Assets\Animations\Fox*Steps.json`)을 재생해 애니메이션 이벤트로 보낸다

소리의 출처와 라이선스는 `Assets\Sounds\README.md`에 있다.

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Audio\AudioModule.h`, `AudioSource.*`, `AudioListener.*` | 모듈 인터페이스, 컴포넌트 | `AudioTests` |
| `Audio\MiniaudioAudio.cpp`, `NullAudio.cpp`, `MiniaudioOffline.h` | 구현, 장치 없는 시험 엔진 | `AudioTests` |
| `ThirdParty\miniaudio\` | miniaudio와 stb_vorbis 소스, 켠 디코더(`MiniaudioLibrary.c`) | — |
