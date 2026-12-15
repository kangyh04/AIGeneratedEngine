# meshoptimizer

[meshoptimizer](https://github.com/zeux/meshoptimizer) v1.3의 소스 일부다. 라이선스는 MIT(`LICENSE.md`)다.

- 받은 곳: https://api.github.com/repos/zeux/meshoptimizer/zipball/v1.3 (커밋 `9e1f07b`)
- 복사한 파일은 `src\`의 `meshoptimizer.h`, `indexgenerator.cpp`(`meshopt_generateVertexRemap` 등), `clusterizer.cpp`(`meshopt_buildMeshlets`), `meshletutils.cpp`(`meshopt_computeMeshletBounds`)뿐이고 고치지 않았다. meshoptimizer는 쓰는 알고리즘의 소스만 더해 빌드하는 방식을 허용한다(원본 README "Add source files to your project's build system"). 다른 함수를 쓰려면 그 함수가 있는 소스를 같은 릴리스에서 더한다.
- `meshoptimizer.vcxproj`는 이 엔진의 정적 라이브러리 프로젝트이고 원본에 없다. 링크하는 것은 변환 도구(`CustomEngine\MeshConverter`)와 그 시험뿐이다.
