# 리소스 (사용법)

게임 리소스의 종류마다 형식, 제약, 빌드에서 하는 일, 출처·라이선스를 적는 법을 모았다. 형식의 세부는 각 기능 문서와 소스 주석(정본)에 있고, 여기서는 그 위치를 가리킨다. 3D 모델을 Blender로 만드는 절차는 [art/blender-assets.md](blender-assets.md)에 있다.

## 공통 규칙

- **위치:** 리소스는 게임 프로젝트의 `Assets\` 아래에 둔다(데모 게임은 `CustomEngine\TechDemo\Assets\`). 빌드가 하위 폴더째 `$(OutDir)Assets\`로 옮기고, 앱은 실행 파일 폴더의 `Assets\`를 에셋 루트로 쓴다.
- **에셋 경로:** 코드·JSON은 리소스를 에셋 루트 기준 상대 경로로 가리킨다. 폴더 구분은 `/`이고 UTF-8이다(예: `Meshes/Fox/Fox.mesh`). 대소문자만 다른 두 경로는 같은 파일이다. 거부하는 경로(루트 밖, 드라이브, 예약된 장치 이름, 끝이 마침표·공백인 이름 등)의 정본은 `Scene\AssetPath.h`의 `AssetFilePath`다.
- **vcxproj 항목:** vcxproj는 와일드카드를 쓰지 않는다. 파일마다 항목을 하나씩 더한다. 항목 종류는 아래 표를 따른다.
  - `JsonSource`: JSON 에셋이다. 아래 "JSON 에셋"을 본다.
  - `CopyFileToFolders`: 그대로 복사한다. `<DestinationFolders>$(OutDir)%(RelativeDir)</DestinationFolders>`를 붙인다.
  - 변환 항목(`MeshSource`·`TextureSource`·`EnvironmentSource`·`FontSource`): 빌드가 엔진 형식으로 바꾼다. 변환이 읽는 부속 파일(버퍼, 이미지)과 README·라이선스 파일은 `None`으로 적는다.
- **git:** 변환 결과(`.mesh`·`.texture`·`.clip`·`.environment`·`.font`)는 git에 올리지 않는다. 원본만 올린다.
- **신뢰하지 않는 입력:** 앱은 리소스를 모두 신뢰하지 않는 입력으로 읽는다. 크기·개수 한도를 넘거나 형식이 틀리면 파일 경로를 담은 `std::runtime_error`다. 예외는 빌드 도구가 읽는 글꼴 원본 하나다(아래 표).
- **색:** JSON에 적는 색은 선형이다. 스프라이트·파티클 PNG와 glTF의 기본색·방출 텍스처는 sRGB로, glTF의 메탈릭-거칠기·노멀·오클루전 텍스처는 선형으로 읽는다.

## 종류

| 종류 | 원본 형식 | vcxproj 항목 | 빌드 결과 | 형식·제약의 정본 |
|---|---|---|---|---|
| Level | JSON(`CustomEngine.Level`) | `JsonSource` | Release는 바이너리, 다른 구성은 그대로 | `Scene\LevelFile.cpp` 머리 주석. Level을 코드로 만들어 `Scene::LevelFile`로 저장해도 되고 손으로 써도 된다 |
| 프리팹 | JSON(`CustomEngine.Prefab`) | `JsonSource` | Release는 바이너리, 다른 구성은 그대로 | [dev/usage/prefabs.md](../dev/usage/prefabs.md), `Scene\LevelFile.cpp` |
| 3D 모델 | glTF 2.0(`.gltf` + `.bin` + PNG) | `MeshSource`(부속은 `None`) | `.mesh`, 이미지마다 `.texture`, 애니메이션마다 `.clip` | [dev/usage/meshes.md](../dev/usage/meshes.md), `MeshConverter\GltfConverter.cpp` 머리 주석 |
| 애니메이션 클립 | JSON | `JsonSource` | Release는 바이너리, 다른 구성은 그대로 | [dev/usage/animation.md](../dev/usage/animation.md) |
| 애니메이터 컨트롤러 | JSON(`CustomEngine.AnimatorController`) | `JsonSource` | Release는 바이너리, 다른 구성은 그대로 | [dev/usage/animation.md](../dev/usage/animation.md) |
| 스프라이트 시트 | JSON(`CustomEngine.SpriteSheet`) + PNG | `JsonSource`(PNG는 `TextureSource`나 `CopyFileToFolders`) | Release는 바이너리, 다른 구성은 그대로(PNG는 `.texture`나 그대로) | [dev/usage/sprites.md](../dev/usage/sprites.md), `Sprites\SpriteSheet.h` |
| 파티클 효과 | JSON(`CustomEngine.ParticleEffect`) + PNG | `JsonSource`(PNG는 `TextureSource`나 `CopyFileToFolders`) | Release는 바이너리, 다른 구성은 그대로(PNG는 `.texture`나 그대로) | [dev/usage/particles.md](../dev/usage/particles.md) |
| 행동 트리 | JSON(`CustomEngine.BehaviorTree`) | `JsonSource` | Release는 바이너리, 다른 구성은 그대로 | [dev/usage/ai.md](../dev/usage/ai.md), `Plugins\AI\BehaviorTree.cpp` 머리 주석 |
| 입력 액션 | JSON(`CustomEngine.InputActions`) | `JsonSource` | Release는 바이너리, 다른 구성은 그대로 | [dev/usage/input.md](../dev/usage/input.md), `Input\InputActions.cpp` 머리 주석 |
| 환경 | Radiance HDR(`.hdr`, 2:1 등장방형) | `EnvironmentSource` | `.environment`(빌드 출력에 해 값) | [dev/usage/environment.md](../dev/usage/environment.md), `Environments\Hdr.h` |
| 글꼴 | TrueType·OpenType(`.ttf`·`.otf`) | `FontSource` | `.font`(SDF 아틀라스) | [dev/usage/ui.md](../dev/usage/ui.md), `FontConverter\FontConversion.h`. 원본은 신뢰하는 파일이어야 한다(stb_truetype가 오프셋을 검사하지 않는다) |
| 소리 | WAV, Ogg Vorbis | `CopyFileToFolders` | 그대로 | [dev/usage/audio.md](../dev/usage/audio.md). FLAC·MP3는 받지 않는다 |

## JSON 에셋

게임 프로젝트에 JSON 파일마다 `JsonSource` 항목을 적는다. 프로젝트는 `..\Json\JsonConversion.props`를 가져와야 한다.

```xml
<JsonSource Include="Assets\Particles\Embers.json" />
```

- **결과:** Release 빌드는 같은 값을 담은 바이너리로 바꾸고, 다른 구성은 원본을 그대로 복사한다. 경로와 `.json` 확장자는 같아서 코드와 다른 에셋이 가리키는 방법은 구성과 상관없다.
- **고치기:** 원본(`Assets\`)을 고치고 빌드한다. Debug 출력의 JSON은 텍스트라 바로 고쳐 실행해 볼 수 있지만, 원본에는 반영되지 않고 원본이 더 새로워지면 다음 빌드가 덮어쓴다. Release 출력은 텍스트 편집기로 고칠 수 없다.
- **문법 오류:** Release 빌드는 파일·줄·칸을 담은 오류로 실패한다. Debug 빌드는 검사하지 않고 복사하므로 앱이 그 파일을 읽을 때 오류가 난다. 형식 이름이나 멤버가 틀린 것은 두 구성 모두 앱이 읽을 때 드러난다.
- **게임 코드에서 읽기:** `Json::Parse(데이터, 출처)`가 텍스트와 바이너리를 모두 읽는다. 파일을 바이트 그대로 읽어 넘긴다. 크기 한도는 `Json\Json.h`의 `c_maxTextBytes`다.

형식을 나누어 읽는 방법과 바이너리의 성질은 [dev/internals/json.md](../dev/internals/json.md)에 있다.

## 이미지(PNG)

스프라이트 시트, 파티클 효과, glTF 텍스처는 PNG만 받는다.

- **디코드:** WIC로 디코드해 RGBA8로 바꾼다. 한 변은 1 이상 `RHI::c_maxTextureSize` 이하다. 정본은 `Sprites\Png.h`의 `DecodePng`다.
- **거부:** 시그니처가 틀리거나, 잘렸거나, CRC가 틀린 청크, IEND 뒤의 데이터가 있으면 거부한다.
- **함정:** CRC는 맞는데 압축 데이터가 깨진 이미지는 오류 없이 빈 픽셀로 읽힐 수 있다(`Png.h`의 `shortcut:`). 이미지를 만드는 도구가 그런 파일을 쓰면 엔진에서 화면으로 확인한다.
- **밉맵과 압축:** glTF 이미지는 빌드가 밉맵이 든 `.texture`로 바꾼다. 스프라이트·파티클 PNG는 `TextureSource`로 적으면 바꾸고, `CopyFileToFolders`로 적으면 밉 없이 그대로 쓴다. 고르는 기준은 [dev/usage/textures.md](../dev/usage/textures.md)에 있다.
- **크기:** 가로·세로(칸이 여럿이면 칸 크기)를 4의 배수로 만든다. 아니면 압축되지 않아 GPU 메모리를 더 쓴다.

## 출처와 라이선스

- **외부 리소스:** 외부에서 받은 리소스는 바꾸지 않은 사본으로 두고, 같은 폴더의 `README.md`에 다음을 적는다.
  - 파일 정보: 형식, 크기(바이트), MD5처럼 사본이 같은지 확인할 값. 저장소에서 받으면 커밋으로 대신할 수 있다(예: `Assets\Meshes\Fox\README.md`)
  - 받은 곳: 페이지 URL, 파일 URL
  - 작가
  - 라이선스: 이름과 법적 문서 URL
- **라이선스 파일:** 라이선스 파일이 따로 있으면 그것도 바꾸지 않고 둔다(예: `Assets\Fonts\OFL.txt`, `Assets\Meshes\Fox\LICENSE.md`).
- **변환 결과:** 원본과 달라진다는 점도 README에 적는다(예: `Assets\Environments\README.md`, `Assets\Fonts\README.md`).
- **데모 에셋:** 이 저장소에서 만든 데모 리소스는 README가 없거나, README가 그렇게 밝힌다. 그런 README에는 다시 만드는 스크립트를 둘 수 있다(예: `Assets\Meshes\Capsule\README.md`).
- **받기 전 확인:** 외부 리소스는 라이선스가 배포 조건에 맞는지(CC0, CC BY, SIL OFL 등) 먼저 확인한다. 데모 게임의 외부 리소스와 라이선스는 다음 README가 정본이다.

| 폴더 | README |
|---|---|
| `Assets\Environments\` | `README.md` |
| `Assets\Fonts\` | `README.md`, `OFL.txt` |
| `Assets\Meshes\Fox\` | `README.md`, `LICENSE.md` |
| `Assets\Sounds\` | `README.md` |

## 새 리소스를 넣는 순서

1. 원본을 `Assets\<종류>\`에 둔다. 외부 리소스면 README를 쓴다.
2. vcxproj에 항목을 더한다(위 표의 항목 종류).
3. 코드나 JSON에서 에셋 경로로 가리킨다. 변환 리소스는 변환 결과의 확장자로 가리킨다(`.gltf`가 아니라 `.mesh`, `TextureSource`면 `.png`가 아니라 `.texture`). `JsonSource`는 결과도 `.json`이다.
4. Debug·Release로 빌드한다. 변환 리소스는 빌드 출력에 오류가 없는지 본다.
5. 실행해서 화면·소리로 확인한다.
