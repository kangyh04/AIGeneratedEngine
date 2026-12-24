# 파티클 (사용법)

GPU 컴퓨트로 움직이는 파티클 효과를 게임오브젝트 자리에서 재생한다. 효과는 JSON 파일 하나(`CustomEngine.ParticleEffect`)이고, 여러 게임오브젝트가 같은 파일을 쓴다. 시트 애니메이션·충돌·깊이 페이드·그림자는 효과마다 켜고 끈다.

엔진 내부 구조는 [internals/particles.md](../internals/particles.md)에 있다.

## 쓰는 법

### 플러그인

파티클은 플러그인이다. 게임이 `Particles::c_plugin`(`Plugins\Particles\ParticlePlugin.h`)을 넘기고 `ParticlePlugin.vcxproj`를 참조·`/WHOLEARCHIVE`로 링크하면, 파티클 모듈과 렌더 패스가 들어간다([usage/game-project.md](game-project.md)). 효과 경로는 에셋 루트(실행 파일 폴더의 `Assets\`) 아래를 기준으로 읽는다.

```cpp
constexpr Plugin c_plugins[] = { Particles::c_plugin };
```

입자를 움직이고 그리는 것은 그래픽스 모듈이다. Null 그래픽스 모듈에서는 이미터만 진행하고 아무것도 보이지 않는다.

### 컴포넌트 `Particles::ParticleSystem`

| 속성 | 뜻 |
|---|---|
| `effect` | 효과 파일의 에셋 경로(예: `"Particles/Embers.json"`). `Start`에서 읽는다 |
| `playOnStart` | 참이면 `Start`에서 재생을 시작한다 |

| 함수 | 하는 일 |
|---|---|
| `Play()` | 주기를 처음부터 시작한다. 재생 중에 불러도 된다. 살아 있는 입자는 그대로 간다 |
| `Stop()` | 방출만 멈춘다. 살아 있는 입자는 그대로 간다 |
| `IsPlaying()` | `Start` 전, `Stop` 뒤, 반복하지 않는 효과가 주기를 마친 뒤에는 거짓 |

`Start` 전에 부른 `Play`·`Stop`은 `playOnStart` 대신 시작 때 재생할지를 정한다.

코드로 붙이고 충돌 때 터뜨리는 예(데모의 떨어지는 상자는 같은 설정을 `Assets\Prefabs\FallingBox.json`에 두고, `DebrisBurst`는 `TechDemo\PhysicsDemo.cpp`에 있다):

```cpp
Particles::ParticleSystem* const debris = box->AddComponent<Particles::ParticleSystem>();
debris->effect = "Particles/Debris.json";
debris->playOnStart = false;

// DebrisBurst::OnCollisionEnter
GetGameObject().GetComponent<Particles::ParticleSystem>()->Play();
```

Level·프리팹 파일의 컴포넌트 항목(`Assets\Prefabs\Campfire.json`):

```json
{ "id": 4, "type": "Particles::ParticleSystem",
  "properties": { "Particles::ParticleSystem": { "effect": "Particles/Flame.json", "playOnStart": true } } }
```

### 효과 파일

형식의 정본은 `Plugins\Particles\ParticleEffect.cpp` 머리 주석이고, 한도는 `Plugins\Particles\ParticleEffect.h`의 `c_max*` 상수다. 모르는 멤버가 있으면 거부한다. 모든 멤버를 적어야 한다(기본값 없음).

| 멤버 | 내용 |
|---|---|
| `format`, `version` | `"CustomEngine.ParticleEffect"`, `1` |
| `maxParticles` | 시스템 하나가 동시에 가지는 입자 수 |
| `emitter` | 방출 모양. 아래 표 |
| `rate`, `bursts` | 초당 개수. 버스트는 `{ "time", "count" }` 배열이고, 시간 순서대로 주기 안에 둔다 |
| `duration`, `loop` | 한 주기의 초, 반복 여부 |
| `lifetime`, `speed` | `[최소, 최대]`. 입자마다 그 사이 값 |
| `gravity` | 표준 중력(`c_standardGravity`)에 곱하는 배율. 음수면 위로 뜬다 |
| `colorOverLife`, `sizeOverLife` | 수명 비율(0~1)에 따른 곡선. 클립 곡선과 같은 형식(`interpolation`·`times`·`values`). 색은 선형 RGBA(알파를 미리 곱하지 않음), 크기는 사각형 한 변의 미터 |
| `blend` | `"translucent"`(반투명, 입자를 먼 것부터 정렬) 또는 `"additive"`(더하기, 정렬 없음) |
| `texture` | 빌드가 PNG로 만든 `.texture`(밉맵 있음, 칸이 여럿이면 `Grid`를 `sheet`와 같게) 또는 PNG(밉 없음)의 에셋 경로. PNG는 알파를 미리 곱하지 않은 이미지다. [usage/textures.md](textures.md) |
| `sheet` | `columns`·`rows`와 `animation`: `"off"`(첫 칸), `"overLifetime"`(수명 동안 모든 칸), `"framesPerSecond"`(초당 칸 수로 반복, `framesPerSecond` 멤버를 함께 씀). 칸 순서는 왼쪽에서 오른쪽, 위에서 아래 |
| `collision` | `enabled`. 켜면 `restitution`(반발)·`friction`(마찰), 둘 다 0~1 |
| `depthFade` | `enabled`. 켜면 `distance`(미터) |
| `castShadows` | 그림자를 드리울지 |

방출 모양은 게임오브젝트의 로컬 공간 기준이다. 월드 행렬(위치·회전·크기)이 위치와 방향에 함께 걸린다.

| `shape` | 추가 멤버 | 위치 | 방향 |
|---|---|---|---|
| `"point"` | 없음 | 원점 | 모든 방향 |
| `"sphere"` | `radius` | 구 안 | 중심에서 바깥으로 |
| `"cone"` | `radius`, `angle`(도) | 로컬 xz 평면의 원판 위 | 로컬 +y에서 `angle` 안 |
| `"box"` | `size`(x, y, z) | 상자 안 | 로컬 +y |

예: 모닥불에서 올라가는 불씨.

```json
{ "format": "CustomEngine.ParticleEffect", "version": 1, "maxParticles": 96,
  "emitter": { "shape": "cone", "radius": 0.05, "angle": 40 },
  "rate": 14, "bursts": [{ "time": 0, "count": 12 }], "duration": 2, "loop": true,
  "lifetime": [1, 1.8], "speed": [0.2, 0.5], "gravity": -0.05,
  "colorOverLife": { "interpolation": "linear", "times": [0, 1], "values": [[1, 0.6, 0.2, 1], [1, 0.2, 0, 0]] },
  "sizeOverLife": { "interpolation": "linear", "times": [0, 1], "values": [0.02, 0.01] },
  "blend": "additive", "texture": "Particles/Ember.texture",
  "sheet": { "columns": 1, "rows": 1, "animation": "off" },
  "collision": { "enabled": false }, "depthFade": { "enabled": false }, "castShadows": false }
```

### 켜고 끄는 기능

- **충돌**: 입자를 크기 절반을 반지름으로 하는 구로 보고, 활성 게임오브젝트의 트리거가 아닌 `BoxCollider`(회전 포함)·`SphereCollider`와 `MeshCollider`(삼각형 앞면, 볼록 방식은 껍질 면)에 튕긴다. 메시 하나의 삼각형 수 한도는 `c_maxParticleMeshTriangles`(`Plugins\Particles\ParticleSimulation.h`)다. Rigidbody가 있든 없든 된다. 캐릭터 컨트롤러의 캡슐은 무시한다. 시스템마다 이미터에서 가까운 콜라이더 `c_maxColliders`개(`Plugins\Particles\ParticleColliders.h`)만 본다. 입자는 물리 모듈에 힘을 주지 않는다.
- **깊이 페이드**: 입자 뒤에 있는 장면 표면까지의 거리가 `distance`보다 짧으면 그 비율만큼 흐려진다. 바닥에 닿은 연기·불꽃이 칼로 자른 듯한 선을 남기지 않는다.
- **그림자**: 방향광 캐스케이드·스포트·점 그림자 맵에 입자를 그린다. 텍스처 알파 × 색 알파가 `c_shadowAlphaCutoff`(`Plugins\Particles\ParticleSimulation.cpp`)보다 작은 픽셀은 그림자를 드리우지 않는다. 반투명 그림자는 없다.

## 한도와 함정

- 효과 파일이 잘못되면 `ParticleSystem::Start`에서, 꺼진 시스템이면 Level이 처음 그려지는 프레임에 `std::runtime_error`를 던진다. 메시지는 "Particle effect file <경로>"로 시작하고 위치를 적는다.
- `.texture`의 칸 수가 `sheet`의 `columns` × `rows`와 다르면 텍스처를 올릴 때 `std::runtime_error`를 던진다(효과와 텍스처 이름을 적는다).
- 입자는 월드 공간에서 움직인다. 태어난 뒤에는 게임오브젝트를 따라가지 않으므로, 움직이는 횃불은 꼬리를 남긴다.
- 한 프레임에 나오는 입자는 게임오브젝트가 지난 프레임에 있던 자리와 지금 자리 사이의 곧은 선에 고르게 나눠 태어난다. 버스트도 그렇다. 회전과 크기는 지금 값을 쓴다.
  - 처음 그리는 프레임, 꺼졌다 켜진 프레임, 세이브를 불러온 프레임에는 모두 지금 자리에서 태어난다.
  - `c_maxEmitterSpeed`(`Plugins\Particles\Emitter.h`)보다 빠른 이동은 순간이동으로 보고 나누지 않는다. 이보다 짧은 순간이동은 그 프레임의 입자가 두 자리 사이에 놓인다. 막으려면 옮기는 프레임에 컴포넌트를 끄고 다음 프레임에 켠다.
- 입자 칸은 `maxParticles`개의 고리다. 차면 가장 오래된 입자를 덮어쓴다. `rate` × 최대 수명 + 버스트가 `maxParticles`보다 크면 입자가 수명 전에 사라진다.
- 게임오브젝트·조상·Level이 비활성이거나 컴포넌트가 꺼져 있으면, 이미터가 멈추고 입자도 움직이지도 그려지지도 않는다. 입자 칸은 남는다.
- 그래픽스가 그리지 않는 프레임(활성 카메라 없음)에는 이미터만 진행한다. 그 프레임에 낳을 입자는 잃는다.
- 디바이스를 다시 만들면 살아 있던 입자는 사라지고, 이미터 상태는 그대로다.
- 충돌은 프레임 끝 위치로만 판정한다. 빠르고 작은 입자는 얇은 콜라이더를 지나칠 수 있고, 비탈에 멈춘 입자는 천천히 미끄러진다. 콜라이더는 물리와 같은 검사를 받아, 크기가 0인 콜라이더 등은 예외를 던진다.
- 조명을 받지 않는다.
- 반투명 효과끼리는 시스템(게임오브젝트 위치) 단위로 먼 것부터 그린다. 두 효과의 입자가 공간에서 섞이면 앞뒤가 틀릴 수 있다. 시스템 안에서는 입자 단위로 정렬한다.
- 파티클은 깊이를 쓰지 않는다. 불투명·월드 스프라이트 뒤, 화면 스프라이트·UI 앞에 그린다.
- 여러 칸이 든 PNG 시트는 칸 가장자리에서 옆 칸의 색이 조금 비칠 수 있다. `.texture`로 바꾸면 칸마다 따로여서 비치지 않는다([usage/textures.md](textures.md)).

## 프레임 시점

| 시점 | 일 |
|---|---|
| 컴포넌트 `Start` | 모듈이 효과 파일을 읽는다(경로마다 한 번 읽고 공유) |
| Level이 처음 그려지는 프레임의 `Render` | 꺼진 시스템까지 효과와 텍스처를 올린다([meshes.md](meshes.md) "미리 올리기"). 입자 칸은 시스템이 시작한 뒤에 만든다 |
| 모듈 `Animate`(DuringPhysics 갱신 뒤, PostPhysics 앞) | 이미터를 프레임 시간만큼 진행하고, 이번 프레임에 낳을 수를 정한다 |
| 그래픽스 `Render` | 그림자 맵 전에 컴퓨트로 낳기 → 움직이기(충돌) → 정렬. 그림자 맵에 그리고, 주 렌더링 뒤 구간에서 그린다 |

## 데모

- 모닥불: `TechDemo\ParticleDemo.cpp`가 `Assets\Levels\Campfire.json`을 읽고, 그 Level이 모닥불 프리팹(`Assets\Prefabs\Campfire.json`)을 두 곳에 배치한다([usage/prefabs.md](prefabs.md)). 시트 애니메이션 불꽃(가산, 깊이 페이드), 정렬되는 연기(반투명, 깊이 페이드), 버스트가 있는 불씨(가산)다.
- 파편: 물리 데모의 떨어지는 상자(`Assets\Prefabs\FallingBox.json`)가 부딪힐 때마다 터뜨린다(`DebrisBurst`, `Assets\Particles\Debris.json`: 반복 없는 버스트, 중력·충돌·그림자).

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Plugins\Particles\` | 효과 파일(`ParticleEffect`), 이미터(`Emitter`), 모듈(`ParticleModule`), 컴포넌트(`ParticleSystem`), 충돌 대상 모으기(`ParticleColliders`), 플러그인 서술자(`ParticlePlugin.h`) | `ParticleTests` |
| `Plugins\Particles\ParticlePass`, `ParticleSimulation`, `Particle*.hlsl` | GPU 낳기·움직이기·충돌·정렬·그리기·깊이 페이드·그림자 | `RHID3D12Tests` |
| `TechDemo\Assets\Particles\`, `TechDemo\Assets\Prefabs\Campfire.json`, `TechDemo\Assets\Levels\Campfire.json` | 데모 효과와 이미지, 모닥불 프리팹과 배치 | `ParticleTests`(데모 에셋 읽기) |
