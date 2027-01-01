#pragma once

#include <cstddef>
#include <cstdint>

namespace nxt::renderer {

/**
 * @brief 마지막 그래프 실행·기록 통계이다. 프레임 로그와 벤치마크 리포트에 쓴다.
 *
 * Renderer::GraphStats는 이 구조체의 별칭이므로 공개 접근 이름은 유지된다.
 */
struct RendererGraphStats {
    std::size_t passCount{0};
    /// @brief 계획된 배리어 단계 수이다. 실행 시 첨부 전이는 렌더 패스가 맡아 기록되지 않는다.
    std::size_t barrierCount{0};
    std::uint64_t transientBytes{0};
    /// @brief 이번 프레임에 재질(set 1 bindless 배열 또는 per-texture) set을 bind한 횟수이다 (4-B2, 5-A2).
    std::size_t materialBinds{0};
    /// @brief 이번 프레임에 씬 패스가 모든 descriptor set을 bind한 총 횟수이다 (5-A4).
    std::size_t descriptorBinds{0};
    /// @brief RHI draw 엔트리 수이다. drawMulti 번들은 1로 센다 (5-A3).
    std::size_t draws{0};
    /// @brief 실제 개별 draw 수이다. drawMulti 번들 안의 draw를 모두 센다 (5-A3).
    std::size_t subDraws{0};
    /// @brief 이번 프레임에 제출한 정점/인덱스 수(인스턴스 곱 포함)이다 (5-A3).
    std::uint64_t vertices{0};
    /// @brief 이번 프레임에 제출한 인스턴스 수이다 (5-A3).
    std::uint64_t instances{0};
    /// @brief 지금까지 기록한 descriptor 수이다 (4-B2, 5-A2). 프레임 공통 set과
    ///        bindless 텍스처·재질 배열 set 기록을 합친 값이며, 프레임 기록 중에는
    ///        재질 uniform 내용만 바꾸고 descriptor는 갱신하지 않는다.
    std::size_t descriptorUpdates{0};
    /// @brief 씬 패스가 만들어 둔 파이프라인 수이다 (4-B2).
    std::size_t pipelineCount{0};
    /// @brief 이번 프레임 기록 중에 만든 파이프라인 수이다. 계약상 0이다 (4-B2).
    std::size_t pipelineCreations{0};
    /// @brief 그림자 맵 한 변의 픽셀 수이다. 그림자 패스가 꺼져 있으면 0이다 (4-C4).
    std::uint32_t shadowResolution{0};
    /// @brief 그림자 맵이 차지하는 예상 GPU 메모리 바이트이다 (4-C4).
    std::uint64_t shadowMemoryBytes{0};
    /// @brief 이번 프레임에 만든 배치 수이다. 인스턴싱이 꺼져 있으면 0이다.
    std::size_t batches{0};
    /// @brief 배치당 인스턴스 수의 중앙값이다. 배치가 없으면 0이다.
    double instancesPerDraw{0.0};
    /// @brief 이번 프레임에 인스턴스 버퍼로 복사한 바이트이다 (4-D2).
    ///        인스턴싱이 꺼져 있거나 배치할 인스턴스가 없으면 0이다.
    std::uint64_t instanceUploadBytes{0};
    /// @brief 현재 살아 있는 인스턴스 슬롯 버퍼 수이다 (4-D2).
    std::size_t instanceBufferCount{0};
    /// @brief 현재 살아 있는 인스턴스 슬롯 버퍼의 총 바이트이다 (4-D2).
    std::uint64_t instanceBufferBytes{0};
    /// @brief 인스턴스 버퍼를 (재)할당한 누적 횟수이다 (4-D2).
    ///        워밍업 뒤에는 늘어나지 않아야 한다.
    std::uint64_t instanceAllocationCount{0};
    /// @brief bindless 힙이 지금까지 발급한 누적 할당 수이다 (5-A4).
    std::uint64_t bindlessAllocations{0};
    /// @brief bindless 힙이 프레임 중 풀을 재할당한 횟수이다 (5-A4). 0이어야 한다.
    std::uint64_t bindlessReallocations{0};
    /// @brief bindless 힙 메타데이터와 재질 uniform buffer가 차지하는 CPU 바이트이다 (5-A4).
    std::uint64_t bindlessMemoryBytes{0};
    /// @brief 이번 프레임에 drawIndirect/drawIndexedIndirect로 기록한 draw 수이다 (5-B2).
    std::size_t indirectDraws{0};
    /// @brief 이번 프레임에 GPU로 복사한 간접 인수 바이트이다 (5-B2).
    std::uint64_t indirectUploadBytes{0};
    /// @brief 현재 살아 있는 간접 GPU 버퍼 수이다 (5-B2).
    std::size_t indirectBufferCount{0};
    /// @brief 현재 살아 있는 간접 GPU 버퍼의 총 바이트이다 (5-B2).
    std::uint64_t indirectBufferBytes{0};
    /// @brief 간접 GPU 버퍼를 할당한 누적 횟수이다 (5-B2). 워밍업 뒤에는 늘지 않아야 한다.
    std::uint64_t indirectAllocationCount{0};
    /// @brief 업로드 큐가 활성인지 여부이다 (5-C2).
    bool uploadQueueActive{false};
    /// @brief 마지막 업로드 배치가 올린 staging 바이트 수이다 (5-C2).
    std::uint64_t uploadBytes{0};
    /// @brief 마지막 업로드 배치의 업로드 요청 수이다 (5-C2).
    std::uint32_t uploadCount{0};

    /// @brief compute 제출 큐가 활성화되어 있는지 (5-C3).
    bool computeQueueActive{false};
    /// @brief 이번 프레임에 제출한 compute dispatch 수 (5-C3).
    std::uint32_t computeDispatches{0};
    /// @brief persistent IBL 자원(irradiance·prefiltered·BRDF LUT)의 GPU 바이트이다 (5-D5).
    std::uint64_t iblMemoryBytes{0};
    /// @brief 후처리 transient 버퍼(hdrScene·bloom)의 예상 GPU 바이트이다 (5-D5).
    std::uint64_t postprocessMemoryBytes{0};
    /// @brief 입자 버퍼와 볼륨 밀도 이미지의 예상 GPU 바이트이다 (6-A4).
    std::uint64_t particleMemoryBytes{0};
    /// @brief 정적 볼륨 텍스처와 전송 함수 LUT가 차지하는 예상 GPU 바이트이다 (6-B1, 6-B3).
    std::uint64_t volumeMemoryBytes{0};
};

} // namespace nxt::renderer
