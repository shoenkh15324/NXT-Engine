#pragma once

// 렌더 패스 계약 (4-A0).
//
// 패스는 호출자가 만든 rhi::RenderPassDesc(부착물 · 크기 · clear 값)를 받아
// begin/end를 기록하고, 부착물 이미지는 만들지 않는다. 프레임 입력은
// FrameContext(drawList · view · projection · 부착물 형식)로 받고, 메시·
// 텍스처 레지스트리는 const 참조로 빌려 쓴다. 패스가 소유하는 것은 파이프라인과
// 패스 전용 정점 버퍼뿐이다.
//
// 패스 그래프(4-A1)가 이 계약 위에 읽기·쓰기 선언을 얹는다. 현재 구현은
// ScenePass와 CopyPass(4-A4)뿐이며, shadow 패스는 후속 단계에서 같은 계약으로 더한다.
