# 저장과 불러오기 (엔진 내부)

쓰는 법은 [usage/save-load.md](../usage/save-load.md)에 있다.

## 나뉜 곳

| 층 | 위치 | 하는 일 |
|---|---|---|
| 스냅샷 | `Scene\WorldSnapshot.*` | World 전체를 JSON 값으로 쓰고 읽는다. 파일을 모른다. 형식의 정본은 `WorldSnapshot.cpp` 머리 주석 |
| 공용 JSON | `Scene\SceneJson.h` | 속성 읽기·쓰기, 부모 검사, 객체 번호. `LevelFile`과 함께 쓴다 |
| 슬롯 | `Scene\SaveModule.*` | 요청을 프레임 끝에 처리하고 슬롯 파일을 쓰고 읽는다. 형식의 정본은 `SaveModule.cpp` 머리 주석 |
| 이어하기 검사 | `Scene\SaveCheck.*`, `App.cpp` | `-savecheck=`. 두 스냅샷에서 처음 다른 자리를 찾는다 |
| 컴포넌트 상태 | `STATE()`, `Component::SaveState`·`LoadState` | 리플렉션 생성기가 `STATE()` 멤버를 `TypeInfo::states`에 넣는다 |
| 모듈 상태 | `Module::SaveState`·`LoadState` | 물리·오디오·입력·AI·애니메이션·파티클 |
| GPU에서 읽기 | `RHI::Device::ReadBuffer`·`ReadTexture` | 파티클 입자와 화면([rhi-mapping.md](../rhi-mapping.md)) |
| 부속 | `Common\Base64.h`, `Common\Fingerprint.h`, `Sprites\Png.*`(인코딩), `Sprites\Thumbnail.h` | 입자·썸네일의 base64, 에셋이 담은 값의 지문([internals/json.md](json.md)), 썸네일 축소 |

## 스냅샷

### 저장

Level·게임오브젝트·Transform·컴포넌트에 순서대로 번호를 매기고, 포인터를 번호로 쓴다. 컴포넌트마다 속성, `STATE()`, `SaveState`가 쓴 것, 시작했는지를 담는다. 그다음 모듈이 자기 상태를 쓴다. 실수는 읽으면 같은 비트가 되는 가장 짧은 10진수로 쓴다.

프레임 사이에만 된다. `World::Update` 중이거나 지우기를 기다리는 객체가 있으면 `std::logic_error`다.

### 불러오기

실패가 World를 건드리지 않도록 읽기와 바꾸기를 나눈다.

1. 스냅샷의 Level들을 World 밖에 만든다(객체 → 부모 → 속성·`STATE()` → 컴포넌트 `LoadState`).
2. 모듈마다 `LoadState`가 자기 상태를 읽고 검사해, 나중에 넣을 함수를 돌려준다.
3. 여기까지 예외가 없으면 바꾼다: 있던 컴포넌트의 `OnDestroy` → 있던 Level 삭제 → 새 Level 투입 → 모듈 순서로 2의 함수 실행.

시작했던 컴포넌트는 `Start`를 다시 받지 않는다. 그래서 `Start`에서 모듈에 등록하던 컴포넌트는 모듈이 저장한 목록으로 다시 들어간다(`StateReader::GetStartedList`). 목록의 순서가 결과에 영향을 주므로 순서까지 저장한다.

### 모듈이 담는 것

| 모듈 | 담는 것 | 담지 않고 다시 만드는 것 |
|---|---|---|
| 물리 | 물체의 순서·번호, 스텝 사이에 남은 시간, 접촉 쌍과 누적 충격량, 중력, 레이어, 발판 기록 | 넓은 단계, 통계, 메시 |
| AI | 트리·에이전트 순서, 내비 메시에 넣은 모양과 제외 원 | 행동 트리 에셋 |
| 애니메이션 | Animator 순서(재생 상태는 Animator가 담는다) | 클립·컨트롤러, 스켈레탈 자세 |
| 파티클 | 시스템 순서·번호, GPU 입자(효과 지문과 함께) | 정렬 목록, 콜라이더 버퍼 |
| 오디오 | 그룹 볼륨·음소거, 리스너 순서, 소스마다 재생 여부와 위치 | 디코더, 도플러 속도 |
| 입력 | 켜진 매핑 컨텍스트와 우선순위 | 눌린 키, 액션의 진행(플레이어가 지금 누르고 있는 것을 따른다) |
| 공간·프리팹·UI·그래픽스 | 없음 | 다음 프레임에 다시 정해진다 |

- **지문:** 행동 트리·컨트롤러·파티클 효과는 에셋이 담은 값의 FNV-1a 64비트를 함께 담는다. 파일 바이트가 아니라 값으로 계산하므로 에셋이 텍스트인 빌드와 바이너리인 빌드가 슬롯을 주고받아도 같다. 불러올 때 에셋의 지문과 다르면 저장한 실행 상태가 맞지 않으므로 그 컴포넌트를 처음부터 시작한다. 막기 위한 값이 아니라 바뀐 것을 알아채는 값이다.
- **오디오 위치:** 디코더의 위치라 들리는 곳보다 소리의 읽기 캐시만큼 앞선다(`MiniaudioAudio.cpp`의 `shortcut:`).

## GPU 입자

1. 저장: `WorldParticles::SaveState`가 그래픽스 모듈의 패스 중 `Particles::GpuParticles`인 것(`ParticlePass`)을 찾아 시스템마다 고리 버퍼 전체를 읽는다.
2. 불러오기: `ParticlePass::ReplaceParticles`가 있던 인스턴스를 모두 버리고 받은 바이트를 들고 있다가, 다음 `Update`에서 인스턴스를 만들 때 초기 내용으로 올린다. 시스템 번호와 효과가 같아도 전 입자를 이어 쓰지 않는다.
3. 다음 `Update` 전에 또 저장하면 들고 있는 바이트를 돌려준다.

GPU가 없는 그래픽스 모듈에는 그 패스가 없어 `gpuParticles`를 쓰지 않는다.

디바이스를 다시 만들면 입자는 빈 고리에서 시작한다([internals/particles.md](particles.md)). 저장과는 다른 경로다.

## 썸네일

저장이 기다리는 프레임에만 `RhiGraphics`가 `SubmitFrame`과 `Present` 사이에 백 버퍼를 읽는다. 스왑 효과 `FLIP_DISCARD`는 `Present` 뒤에 백 버퍼 내용을 버리기 때문이다. `ShrinkBgra`가 상자 평균으로 줄이고, 저장 모듈이 24비트 PNG로 인코딩해 base64로 넣는다.

읽는 도중 디바이스를 잃으면 썸네일을 비우고 넘어간다. 그때 입자도 읽지 못하면 그 저장은 실패로 끝나고, 다음 프레임이 디바이스를 다시 만든다.

## 슬롯 파일 쓰기

쓰다가 끊겨도 전 슬롯이 남게 한다.

1. `<슬롯>.json.tmp`에 쓰고 `FlushFileBuffers`.
2. 슬롯 파일이 없으면 `MoveFileExW(MOVEFILE_WRITE_THROUGH)`로 이름을 바꾼다.
3. 있으면 백업 이름(`.json.bak`)을 주어 `ReplaceFileW`로 바꾸고 백업을 지운다. 백업 이름을 주지 않으면 `ERROR_UNABLE_TO_MOVE_REPLACEMENT`일 때 전 파일이 사라진다. `ERROR_UNABLE_TO_MOVE_REPLACEMENT_2`면 전 파일이 백업 이름에 남으므로 되돌린다.

폴더는 `SHGetKnownFolderPath(FOLDERID_SavedGames)` 아래 게임 이름이고, 첫 저장이 만든다.

근거: [ReplaceFileW](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-replacefilew), [MoveFileExW](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-movefileexw), [파일 이름 규칙](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file).

## 슬롯 파일 읽기

슬롯은 `Json::WriteBinary`로 쓴 객체 하나다. `world`를 마지막 멤버로 써서, 목록(`ListSlots`)은 `Json::ParseBinaryUntil`로 그 앞까지만 파일에서 읽는다. 잘린 파일은 머리의 크기가 파일과 달라 목록에서도 오류이고, `world` 안의 손상은 전부 읽는 불러오기에서 드러난다. 텍스트 JSON 슬롯은 앞부분만 읽을 수 없어 목록도 통째로 해석한다.

## `-savecheck`

같은 프레임을 두 번 돌려 비교하려면 바깥에서 오는 값이 같아야 한다.
- 프레임 시간을 고정한다. 물리 스텝 길이와 다른 값이라 스텝 사이에 남은 시간도 검사에 들어간다(`App.cpp`의 `c_saveCheckFrameSeconds`).
- 입력은 Null 입력 모듈이다.
- 물리 스텝에 걸린 시간은 0으로 보고한다(`PhysicsModule::SetStepsTimed`). 화면 글자에 들어가는 실제 시계 값이기 때문이다.
- 비교에서 빼는 것은 오디오 소스의 재생 위치(`cursor`)뿐이다. 오디오 스레드가 장치 시계로 옮기는 값이다. 재생 여부(`playing`)는 비교한다.

## 한계

- 저장·불러오기는 게임 스레드에서 한 프레임에 끝낸다.
- 클립 파일에는 지문이 없다. 저장한 시간이 바뀐 클립의 길이를 넘을 때만 Animator를 다시 시작한다.

## 시험

- `SaveTests`(GPU 없음): 물리·AI·애니메이션·파티클·오디오가 있는 장면을 저장하고, 같은 World와 새 World에 불러와 매 프레임 비트 비교(넓은 단계마다), 왕복, 관대하게 읽기, 거부되는 데이터가 World를 바꾸지 않음, 실수 왕복, base64, 슬롯 파일(이름 규칙·덮어쓰기·잠긴 파일·잘린 파일·깨진 파일·텍스트 JSON 슬롯·썸네일), 에셋이 텍스트일 때와 바이너리일 때의 이어하기, `SaveCheck`, 켜진 매핑 컨텍스트.
- `RHID3D12Tests`: `ReadBuffer`·`ReadTexture`(행 간격이 256의 배수가 아닌 텍스처 포함), 입자 저장·불러오기 뒤 비트 비교, 실행 중 텍스처.
- `SpriteTests`: PNG 인코딩 왕복, 축소.
- 슬롯 목록 데모(`SaveMenu`)와 저장 중 디바이스를 잃는 경우는 자동 시험이 없다.
