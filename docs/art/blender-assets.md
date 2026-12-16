# Blender로 3D 모델 만들기 (사용법)

Blender에서 정적 메시(PBR 재질, 노멀 맵)와 스키닝 메시(뼈대, 애니메이션)를 만들어 glTF 2.0으로 내보내고, 엔진 빌드가 바꿔 화면에 띄우는 절차다. Claude가 Blender MCP로 Blender를 다루는 경우를 기준으로 적었다. 사람이 Blender를 직접 다룰 때도 장면 규칙과 내보내기 설정은 같다.

엔진이 glTF에서 받는 것의 정본은 [dev/usage/meshes.md](../dev/usage/meshes.md)와 `MeshConverter\GltfConverter.cpp` 머리 주석이다. 리소스 공통 규칙은 [art/resources.md](resources.md)에 있다.

## 역할

| 누가 | 하는 일 |
|---|---|
| 사람 | 만들 모델과 모양·크기·동작을 정한다. Blender를 실행한다(GUI 연결이면 MCP 애드온 서버를 켠다). 결과 화면을 보고 받아들일지 정한다 |
| Claude | Blender MCP로 장면을 살피고 bpy 코드로 메시·재질·뼈대·액션을 만든다. glTF로 내보낸다. 게임 프로젝트에 넣고 빌드·실행해 변환 오류와 화면을 확인한다 |

## Blender MCP 연결

두 방식이 있다.

- **GUI 연결:** Blender를 켜고 MCP 애드온의 서버를 시작한다(`localhost:9876`). `execute_blender_code`(bpy 코드 실행), `get_objects_summary`(장면 구성), `render_viewport_to_path`(뷰포트 이미지) 같은 도구가 켜진 Blender를 다룬다. 사람이 같은 화면을 보며 고칠 수 있다.
- **CLI(백그라운드):** `*_for_cli` 도구는 `.blend` 파일을 `blender --background`로 열어 코드를 돌린다. MCP 서버가 `blender` 실행 파일을 PATH에서 찾으므로, 없으면 `BLENDER_PATH` 환경 변수에 경로를 줘야 한다.
- **직접 실행:** 같은 bpy 코드를 스크립트로 저장해 바로 돌려도 된다.

```
blender --background --factory-startup --python make_model.py -- <출력 폴더>
```

- **장면 다루기:** 장면을 바꾸기 전에 장면 구성(컬렉션, 오브젝트, 이름)을 먼저 본다. 사람이 만든 오브젝트를 지우거나 덮어쓰지 않는다.

## 장면 규칙

### 공통

- **단위와 축:** 미터다. Blender는 +Z가 위이고, 내보내기의 +Y Up 설정이 glTF·엔진의 +Y 위로 바꾼다.
- **파일 단위:** glTF 하나가 모델 하나다. 내보낼 오브젝트만 선택하고 선택한 것만 내보낸다(카메라·조명 등은 빼고).
- **변환:** 노드 변환은 변환이 구워 모델 공간 하나로 합친다. 모디파이어는 내보내기에서 적용한다.
- **UV:** 텍스처를 쓰는 메시는 UV 맵 하나(`TEXCOORD_0`)를 둔다. 0~1 밖의 UV는 glTF 샘플러의 반복 방식대로 그린다. 타일링하는 모델은 내보낸 `.gltf`의 `samplers`에서 `wrapS`·`wrapT`를 확인한다([dev/usage/textures.md](../dev/usage/textures.md)).
- **이미지:** PNG로 두고, 한 변은 `RHI::c_maxTextureSize` 이하다. 가로·세로를 4의 배수로 만들어야 압축된다. 밉맵은 빌드가 만든다.

### 재질

Principled BSDF 하나로 만든다. 연결 방법은 다음과 같다.

| 엔진 재질 입력 | Blender 연결 | 이미지 색 공간 |
|---|---|---|
| 기본색 | Image Texture → Base Color | sRGB |
| 메탈릭·거칠기 | 한 이미지(초록 = 거칠기, 파랑 = 메탈릭) → Separate Color → Green은 Roughness, Blue는 Metallic | Non-Color |
| 노멀 | Image Texture → Normal Map(탄젠트 공간) → Normal. 방향 규약은 glTF와 Blender가 같다(OpenGL 방향) | Non-Color |
| 계수 | 텍스처 없이 Base Color·Metallic·Roughness 값 | — |

- **무시되는 것:** 알파 블렌드, 양면, 다른 셰이더 노드. 엔진은 불투명으로 그리고 뒷면을 버린다. 재질의 Backface Culling이 꺼져 있으면 glTF에 `doubleSided: true`로 나가므로, 그리는 방식과 맞추려면 켠다(`material.use_backface_culling = True`).
- **면 방향:** 면 법선이 바깥을 보게 한다. 엔진은 뒷면을 그리지 않는다.

### 스키닝 메시와 애니메이션

- **파일:** 스킨이 있는 메시는 그 파일의 유일한 메시여야 한다. 정적 소품은 따로 내보낸다.
- **뼈대 구성:**
  - 리그(Armature) 오브젝트를 메시의 부모로 두고, 메시에 Armature 모디파이어를 단다.
  - 뼈 이름은 모두 있고 서로 달라야 한다. 뼈 수는 `Meshes::c_maxJoints` 이하다.
  - 메시 오브젝트의 변환은 스킨에서 무시되므로 적용해 둔다.
- **가중치:**
  - 모든 정점이 뼈 하나 이상에 가중치를 가져야 한다. 가중치가 모두 0인 정점은 거부된다.
  - 엔진은 정점당 영향 4개(`JOINTS_0`·`WEIGHTS_0` 한 벌)만 받고, 가중치 합을 1로 맞춘다. 확인한 샘플의 내보내기 결과도 한 벌이었다.
- **액션:**
  - 액션 하나가 glTF 애니메이션 하나이고, 엔진 클립 `<glTF 이름>.<액션 이름>.clip` 하나가 된다.
  - 액션 이름이 파일 이름이 되므로 `.`·`/`를 쓰지 않고, 대소문자만 다른 이름을 두지 않는다. Blender가 붙이는 `Action.001` 같은 이름은 바꾼다.
- **키:**
  - 키는 뼈의 위치·회전·크기에만 넣는다. 오브젝트 자체의 애니메이션과 셰이프 키(모프 타깃) 애니메이션은 변환이 거부한다.
  - 클립 길이는 마지막 키 시각이고 반복 재생한다. 반복하는 동작은 첫 키와 마지막 키를 같게 둔다.

## 내보내기

```python
bpy.ops.export_scene.gltf(
    filepath=path,                  # <이름>.gltf
    export_format='GLTF_SEPARATE',  # .gltf + .bin + 이미지 파일 (GLB와 내장 이미지는 엔진이 거부)
    use_selection=True,             # 고른 오브젝트만
    export_apply=True,              # 모디파이어 적용
    export_yup=True,                # +Y 위
    export_tangents=False,          # 노멀 맵이 있으면 엔진 변환이 MikkTSpace 탄젠트를 만든다
    export_image_format='AUTO',     # PNG 원본은 PNG로
    export_animations=True,         # 정적 메시는 False
    export_skins=True,              # 정적 메시는 False
)
```

- **확인할 것:** 내보낸 `.gltf`에 `extensionsRequired`가 없어야 한다(있으면 엔진이 거부). 이미지 `uri`는 상대 경로 PNG여야 한다.
- **경고:** 메탈릭·거칠기를 한 이미지에서 나눠 연결하면 "More than one shader node tex image used for a texture" 경고가 나온다. 샘플러에 관한 경고다. 엔진은 샘플러에서 반복 방식만 쓰므로, `.gltf`의 `samplers`에서 `wrapS`·`wrapT`가 뜻한 값이면 무시한다.

## 엔진에 넣기

1. **파일 놓기:** `.gltf`·`.bin`·PNG를 게임의 `Assets\Meshes\<모델>\`에 둔다.
2. **vcxproj 항목:** `.gltf`는 `MeshSource`, 나머지는 `None`으로 더한다([dev/usage/meshes.md](../dev/usage/meshes.md)).
3. **빌드:** Debug로 빌드한다. 변환이 실패하면 빌드 출력의 오류가 `.gltf`와 이유를 가리킨다.
4. **장면에 놓기:** 정적 메시는 `MeshRenderer::mesh`, 스키닝 메시는 `SkinnedMeshRenderer::mesh`에 `.mesh` 경로를 준다.
5. **재생:** 클립 재생은 컨트롤러로 정한다. 장면 함수에서 `Animator::Play`를 부르면 애니메이션 모듈이 아직 없어 실패한다. 클립 하나를 반복하는 컨트롤러는 다음과 같다.

```json
{
  "format": "CustomEngine.AnimatorController",
  "version": 1,
  "parameters": [],
  "layers": [
    {
      "name": "Base", "blending": "override", "weight": 1, "mask": [],
      "defaultState": "Bend",
      "states": [ { "name": "Bend", "clip": "Meshes/MyTail/MyTail.Bend.clip", "transitions": [] } ],
      "anyStateTransitions": []
    }
  ]
}
```

6. **실행:** 게임을 실행해 화면을 본다. 종료 코드 0과 Debug 디버그 레이어 로그 `0 messages`도 확인한다.

## 확인한 범위

- **확인한 것:** 이 절차는 Blender 5.3에서 확인했다.
  - 정적 메시: 1 m 상자, 기본색·메탈릭-거칠기·노멀 텍스처, `TANGENT` 없이 내보냄
  - 스키닝 메시: 원기둥, 뼈 셋, 반복 액션 하나
  - 텍스처 없는 계수 재질 메시: 데모 캐릭터 캡슐(`Assets\Meshes\Capsule`, 만든 스크립트는 그 폴더 `README.md`)
  - 메시 콜라이더용 메시: 데모 언덕 지형·볼록 바위·공·닫힌 고리(`Assets\Meshes\Hill`, 만든 스크립트는 그 폴더 `README.md`)
  - 단계: 내보내기 → 엔진 빌드 변환 → 실행 화면(텍스처, 휘는 자세, 그림자)
- **확인하지 않은 것:** MCP GUI 연결로 실행하는 단계, 0~1 밖의 UV와 반복 방식 내보내기, 방출·오클루전 텍스처, 여러 재질, 여러 액션, 노멀 맵이 화면에 주는 효과의 크기.
