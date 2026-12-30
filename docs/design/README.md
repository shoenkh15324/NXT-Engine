# NXT Engine 설계 문서

이 폴더는 NXT Engine의 **설계(Architecture)**를 설명하는 문서 모음입니다.

코드를 읽기 전에 "이 엔진은 어떻게 돌아가는가"를 이해하고 싶다면 이 문서들을 순서대로 읽어 보세요.
빠르게 관련 파일·테스트·검증 명령을 찾아야 한다면 [01-code-map.md](01-code-map.md)를 먼저 확인하세요.

## 읽기 순서 (초보자용)

| 순서 | 문서 | 설명 |
|:--:|---|---|
| 1 | [00-glossary.md](00-glossary.md) | 용어 사전. 모르는 단어가 나오면 여기서 먼저 확인하세요. |
| 2 | [01-overview/architecture.md](01-overview/architecture.md) | 전체 구조. 엔진 레이어, 데이터·스레드 흐름, Phase 4·5 렌더링 아키텍처를 설명합니다. |
| 3 | [02-components/](02-components/README.md) | 개별 컴포넌트 설계. 각 모듈이 어떤 책임을 가지는지. |
| 4 | [03-pipeline/](03-pipeline/README.md) | 렌더링 파이프라인. 초기화부터 프레임 처리, 종료까지의 흐름. |
| 5 | [04-data-flow/mesh-loading.md](04-data-flow/mesh-loading.md) | 메시 로딩 데이터 흐름. 파일부터 GPU에 올리기까지. |
| 6 | [04-data-flow/texture-loading.md](04-data-flow/texture-loading.md) | 텍스처 로딩 데이터 흐름. 이미지 디코딩부터 sampler·descriptor 연결까지. |

## 폴더별 역할

| 폴더 | 내용 |
|---|---|
| `01-overview/` | 숲을 보는 눈. 전체 구조와 큰 그림. |
| `02-components/` | 나무를 보는 눈. 각 모듈의 책임과 내부 구조. |
| `03-pipeline/` | 파이프라인을 보는 눈. 렌더링이 어떤 단계로 실행되는지. |
| `04-data-flow/` | 데이터를 보는 눈. 파일이 어떻게 GPU 버퍼가 되는지. |

## 기여자를 위한 참고

새로운 기능을 추가하거나 설계를 변경할 때는:
1. 관련 컴포넌트 문서(`02-components/`)를 먼저 업데이트하세요.
2. 실행 순서가 바뀌었다면 `03-pipeline/`를 업데이트하세요.
3. 데이터 경로가 바뀌었다면 `04-data-flow/`를 업데이트하세요.

모든 문서는 **한국어**로 작성되며, 초보자가 이해하기 쉬운 언어를 지향합니다.
