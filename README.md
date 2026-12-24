# DirectX 11 Renderer

DirectX와 친해지기 위한 프로젝트

CPP, HLSL 사용.

Phong, PBR 셰이딩, 후처리, 최적화 까지 구현.

![쇼케이스](docs/showcase.png)

[기술 문서](docs/TECHNICAL.md)

## 기능
- **렌더링**: Phong, PBR, 노멀 맵, 그림자, 스카이박스, 환경맵 반사(IBL), MSAA
- **후처리**: 블룸, 톤매핑(Reinhard / ACES), FXAA
- **최적화**: 컬링, 인스턴싱, LOD, GPU 프로파일링

## 요구 사항
- Windows 10 이상 (x64), DirectX 11 지원 GPU
- Visual Studio 2026 또는 Build Tools 2026 (C++ 데스크톱 개발, 도구 집합 v145)
- Windows 10 이상 SDK

## 빌드와 실행
1. 저장소 받기
   ```
   git clone https://github.com/JEoNWS/DirectX.git
   ```
2. `CppShader/CppShader.sln` 열기
3. 구성을 `Release | x64`로 바꾸고 솔루션 다시 빌드
4. `CppShader/x64/Release/CppShader.exe` 실행

## 조작
| 입력 | 동작 |
|---|---|
| W A S D | 카메라 이동 |
| 마우스 오른쪽 드래그 | 카메라 회전 |
| F1 | UI 숨기기 / 보이기 |

## 외부 라이브러리
- Dear ImGui
- stb_image

## 에셋
- 환경맵: Spruit Sunrise (Greg Zaal, Poly Haven, CC0)