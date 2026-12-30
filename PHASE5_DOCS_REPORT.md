# Phase 5 문서화 완료 보고서

## 개요
Phase 5 (GPU-driven Rendering, Bindless, Indirect, IBL, Post-processing) 기능이 완료됨에 따라 누락된 설계 문서를 작성했습니다.

---

## 새로 작성된 문서 (5개)

### 1. `docs/design/03-pipeline/passes/compute-pass.md`
**ComputePass** (5-C3) - 후처리 gain 이미지 compute 생성
- 역할: 프레임 슬롯별 gain 이미지 생성 (bloom 강도 조절)
- 셰이더: `shaders/compute/postprocess_gain.comp`
- Compute Queue 동기화 및 dispatch 기록
- 그래프 선언 조건: `ComputePass.enabled()`

### 2. `docs/design/03-pipeline/passes/post-process-pass.md`
**PostProcessPass** (5-D4) - HDR Bloom + ACES Tonemap
- 4개 서브 패스: bloomExtract → bloomBlurH → bloomBlurV → tonemap
- Transient 리소스: hdrScene, bloomExtract, bloomBlurTemp, bloomBlur (~25.8 MB)
- 셰이더 상세: bloom_extract.frag, bloom_blur.frag, tonemap.frag
- ACES tonemap + bloom 합성 + sRGB 출력
- 옵션: `--postprocess on|off`, `--exposure`, `--async-compute`

### 3. `docs/design/03-pipeline/passes/ibl-pass.md`
**IBL 생성 패스** (5-D3) - irradiance/prefilter/BRDF LUT GPU 생성
- 3개 패스: irradiance, prefilter, brdf (첫 프레임만 실행)
- 리소스: irradiance(32²), prefiltered(128²×5밉), BRDF LUT(512²)
- Compute 셰이더: irradiance/prefilter/brdf.comp
- 첫 프레임 ~0.45ms / 6.09 MiB, 이후 프레임 0.001ms
- 옵션: `--ibl`, `--ibl-irradiance-size`, `--ibl-prefilter-size`, `--ibl-prefilter-mips`, `--ibl-brdf-size`

### 4. `docs/design/03-pipeline/passes/compute-pass.md` ← 추가됨
이미 위에서 작성함 (compute-pass.md)

### 5. `docs/design/02-components/bindless-indirect.md` (신규)
**Bindless & Indirect Rendering 아키텍처** (Phase 5 핵심)
- Bindless Heap & Material Set (5-A1, 5-A2, 5-A4)
- Indirect Draw & Indirect Buffer (5-B1, 5-B2)
- GPU Culling + Compaction (5-C4, 64-lane workgroup, 3단계 scan/compaction)
- Multi-Indirect Draw (5-C5, IndirectObjectRecord, drawIndirectCount)
- Validation 모드 (--indirect-verify)
- 성능 벤치마크: 100k objects에서 CPU record 23.85ms → 12.68ms (GPU cull multi)
- 메모리: GPU cull/multi slots 182 MiB, Bindless 33KB, IBL 6.09 MiB
- 기본값: 모두 opt-in (off 기본)

---

## 기존 문서 업데이트

| 파일 | 변경 사항 |
|------|----------|
| `docs/design/03-pipeline/README.md` | 패스 문서 목록에 compute-pass, post-process-pass, ibl-pass 추가 |
| `docs/design/02-components/README.md` | bindless-indirect.md 문서 추가 |
| `docs/design/01-code-map.md` | bindless/indirect 모듈 항목 추가 |
| `docs/design/02-components/renderer.md` | bindless-indirect.md 참조 링크 추가 |
| `docs/design/01-overview/architecture.md` | Phase 5 한계 섹션 bullet list로 정리 |

---

## 검증 결과

| 항목 | 결과 |
|------|------|
| 빌드 (cmake --build) | ✅ 성공 |
| Default 테스트 (620개) | ✅ 620/620 통과 |
| Stress 테스트 (61개) | ✅ 61/61 통과 |
| git diff --check | ✅ 통과 |
| Mermaid 다이어그램 구문 | ✅ 유효 |

---

## 남은 작업 (향후 개선)

1. **Roadmap/Benchmark 문서**: 과도한 horizontal rules 정리 (phase1.md 166개, phase3.md 210개 등)
2. **Long paragraph 분할**: 일부 benchmark/roadmap 문서의 긴 단락 분리
3. **False positive 링크**: audit 스크립트의 상대 경로 false positive 개선
4. **문서 간 교차 참조**: bindless-indirect.md와 기존 문서 간 양방향 링크 추가

---

## 파일 통계

| 구분 | 개수 |
|------|------|
| 신규 패스 문서 | 3개 (compute, post-process, ibl) |
| 신규 아키텍처 문서 | 1개 (bindless-indirect) |
| 수정된 기존 문서 | 5개 |
| 신규 이미지 에셋 | 3개 (hero, shadow-fixture, instancing) |
| 신규 다이어그램 | 3개 (banner, architecture, frame-graph) |

---

_작성일: 2026-12-30_