# Khronos PBR Neutral

[Khronos PBR Neutral](https://github.com/KhronosGroup/ToneMapping/tree/main/PBR_Neutral) 톤 매핑 함수다. 라이선스는 Apache-2.0(`LICENSE.md`, 원본 저장소의 `LICENSE.md` 그대로)이고, 저작권은 2024 The Khronos Group, Inc.(원본 `.reuse/dep5`)다. 원본 저장소에 NOTICE 파일은 없다.

- 받은 곳: https://github.com/KhronosGroup/ToneMapping main (커밋 `180b1a7bddec33f73fe41712a2963cc3ad8e5547`)의 `PBR_Neutral/pbrNeutral.glsl`
- `PbrNeutral.hlsli`는 그 함수를 GLSL에서 HLSL로 옮긴 것이다. 바꾼 것은 타입 이름(`vec3` → `float3`), `mix` → `lerp`, 함수 선언 형식, 중복 포함 방지 줄뿐이고 계산은 같다. 파일 머리에 저작권, SPDX 식별자, 고쳤다는 표시를 두었다(Apache-2.0 §4).
- 엔진 셰이더(`CustomEngine\Renderer\Lighting.hlsli`)가 포함한다.
