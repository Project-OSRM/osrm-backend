#include "engine/routing_algorithms/many_to_many.hpp"

#include "engine/routing_algorithms/routing_base.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <utility>

#include <boost/assert.hpp>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace osrm::engine::routing_algorithms::ch
{
namespace
{
// Signed seeds are biased into unsigned SIMD lanes. Finite sweep labels must stay below
// INF_U32; adding an edge to an unreachable lane cannot wrap because INF_U32 + MAX_SAFE_EDGE
// fits in a uint32_t.
constexpr std::int64_t BIAS = 1LL << 28;
constexpr std::uint32_t INF_U32 = 1U << 31;
constexpr std::int64_t MAX_SAFE_EDGE = (1LL << 29) - 1;
// Endpoints use a tighter range than intermediate labels. The other endpoint's offset
// can be negative, so it must be applied before checking the final value.
constexpr std::int64_t MAX_SAFE_PATH = (1LL << 30) - 1;
constexpr std::size_t MAX_TILE = 128;
constexpr std::size_t MAX_BATCH_BYTES = 128 * 1024 * 1024;
constexpr unsigned MAX_UNION_NODES = 128 * 1024;
constexpr std::size_t MAX_UNION_ARCS = 1024 * 1024;
constexpr std::size_t MAX_SIDE_ENDPOINTS = 32 * 1024;
constexpr std::size_t MAX_SIDE_SEEDS = 128 * 1024;

inline bool canEncodeSeed(std::int64_t w, std::int64_t d)
{
    return (w + BIAS) >= 0 && (w + BIAS) <= MAX_SAFE_PATH && (d + BIAS) >= 0 &&
           (d + BIAS) <= MAX_SAFE_PATH;
}

struct CompactEdge
{
    std::uint32_t target;
    std::uint32_t w;
    std::uint32_t d;
};

struct PathBound
{
    unsigned Weight = INF_U32;
    unsigned Duration = INF_U32;

    void include(unsigned weight, unsigned duration)
    {
        if (Weight == INF_U32)
        {
            Weight = weight;
            Duration = duration;
        }
        else
        {
            Weight = std::max(Weight, weight);
            Duration = std::max(Duration, duration);
        }
    }

    bool tryExtendTo(PathBound &next, const CompactEdge &edge) const
    {
        if (Weight == INF_U32)
            return true;
        const auto weight = std::uint64_t{Weight} + edge.w;
        const auto duration = std::uint64_t{Duration} + edge.d;
        if (weight >= INF_U32 || duration >= INF_U32)
            return false;
        next.include(static_cast<unsigned>(weight), static_cast<unsigned>(duration));
        return true;
    }
};

struct Seed
{
    NodeID node;
    std::uint32_t idx;
    std::int64_t w;
    std::int64_t d;
    std::int64_t app;
    unsigned union_id = SPECIAL_NODEID;
};

struct UnionNode
{
    NodeID orig;
    std::uint32_t fwd_begin;
    std::uint32_t fwd_end;
    std::uint32_t bwd_begin;
    std::uint32_t bwd_end;
    std::uint32_t up_indeg;
    std::uint32_t dn_indeg;
    std::uint8_t flags; // bit 0: scanned, bit 1: in_up, bit 2: in_dn
};

class NodeLookup
{
  public:
    std::pair<unsigned, bool> findOrInsert(NodeID node, unsigned next_id)
    {
        BOOST_ASSERT(node != SPECIAL_NODEID);
        auto *slot = &findSlot(node);
        if (slot->Node == node)
            return {slot->Index, false};
        if (next_id == MAX_UNION_NODES)
            return {SPECIAL_NODEID, false};
        if (next_id == m_slots.size() / 2)
        {
            auto old_slots = std::move(m_slots);
            m_slots = std::vector<Slot>(old_slots.size() * 2);
            --m_shift;
            for (const auto &old : old_slots)
                if (old.Node != SPECIAL_NODEID)
                    findSlot(old.Node) = old;
            slot = &findSlot(node);
        }
        *slot = {node, next_id};
        return {next_id, true};
    }

    std::size_t bytes() const { return m_slots.capacity() * sizeof(Slot); }

  private:
    struct Slot
    {
        NodeID Node = SPECIAL_NODEID;
        unsigned Index = 0;
    };

    Slot &findSlot(NodeID node)
    {
        const auto hash = std::uint64_t{node} * 0x9e3779b97f4a7c15ULL;
        auto pos = static_cast<std::size_t>(hash >> m_shift);
        const auto mask = m_slots.size() - 1;
        while (m_slots[pos].Node != SPECIAL_NODEID && m_slots[pos].Node != node)
            pos = (pos + 1) & mask;
        return m_slots[pos];
    }

    static constexpr unsigned INITIAL_SLOTS = 256;
    std::vector<Slot> m_slots = std::vector<Slot>(INITIAL_SLOTS);
    int m_shift = 64 - std::countr_zero(INITIAL_SLOTS);
};

// Scratch belongs to the request, not the worker or the shared facade.
struct Workspace
{
    NodeLookup lookup;
    std::vector<UnionNode> nodes;
    std::vector<CompactEdge> fwd_edges, bwd_edges;
    std::vector<std::uint32_t> q_up, q_dn;
    std::vector<std::uint32_t> up_order, dn_order;
    std::vector<std::uint32_t> dist_w, dist_d;
    std::vector<std::uint64_t> mask; // 2 words per union node (supports tile <= 128)

    unsigned getUid(NodeID node)
    {
        const auto [uid, inserted] = lookup.findOrInsert(node, static_cast<unsigned>(nodes.size()));
        if (inserted)
            nodes.push_back({node, 0, 0, 0, 0, 0, 0, 0});
        return uid;
    }

    std::size_t graphBytes() const
    {
        return lookup.bytes() + nodes.capacity() * sizeof(UnionNode) +
               (fwd_edges.capacity() + bwd_edges.capacity()) * sizeof(CompactEdge) +
               (q_up.capacity() + q_dn.capacity() + up_order.capacity() + dn_order.capacity()) *
                   sizeof(std::uint32_t);
    }
};

struct BatchedResult
{
    std::vector<EdgeDuration> Durations;
    std::vector<bool> FallbackCells;

    void markFallback(std::size_t cell)
    {
        if (FallbackCells.empty())
            FallbackCells.resize(Durations.size());
        FallbackCells[cell] = true;
    }
};

// Vectorized 4-wide NEON (or auto-vectorized scalar) edge relaxation: dst[0..L_pad) = min(dst, src
// + (ew, ed))
inline void relaxDenseDuration(std::uint32_t *__restrict dw,
                               std::uint32_t *__restrict dd,
                               const std::uint32_t *__restrict sw,
                               const std::uint32_t *__restrict sd,
                               std::uint32_t ew,
                               std::uint32_t ed,
                               std::size_t L_pad)
{
#if defined(__ARM_NEON)
    const uint32x4_t vew = vdupq_n_u32(ew);
    const uint32x4_t ved = vdupq_n_u32(ed);
    for (std::size_t s = 0; s < L_pad; s += 4)
    {
        const uint32x4_t wc = vaddq_u32(vld1q_u32(sw + s), vew);
        const uint32x4_t dc = vaddq_u32(vld1q_u32(sd + s), ved);
        const uint32x4_t cur_w = vld1q_u32(dw + s);
        const uint32x4_t cur_d = vld1q_u32(dd + s);
        const uint32x4_t lt = vcltq_u32(wc, cur_w);
        const uint32x4_t eq = vceqq_u32(wc, cur_w);
        const uint32x4_t take = vorrq_u32(lt, vandq_u32(eq, vcltq_u32(dc, cur_d)));
        vst1q_u32(dw + s, vbslq_u32(take, wc, cur_w));
        vst1q_u32(dd + s, vbslq_u32(take, dc, cur_d));
    }
#else
    for (std::size_t s = 0; s < L_pad; ++s)
    {
        const std::uint32_t wc = sw[s] + ew;
        const std::uint32_t dc = sd[s] + ed;
        if (wc < dw[s] || (wc == dw[s] && dc < dd[s]))
        {
            dw[s] = wc;
            dd[s] = dc;
        }
    }
#endif
}

// Register-tiled downward sweep for one node u across all its incoming edges [eb, ee):
// keeps 16 lanes (4 NEON regs for w + 4 for d) pinned in CPU registers across the entire edge loop!
inline void sweepDownNodeTiled(std::uint32_t *__restrict dst_w,
                               std::uint32_t *__restrict dst_d,
                               const std::uint32_t *__restrict all_w,
                               const std::uint32_t *__restrict all_d,
                               const std::uint64_t *__restrict all_mask,
                               const CompactEdge *__restrict edges,
                               std::uint32_t eb,
                               std::uint32_t ee,
                               std::size_t L_pad,
                               std::uint64_t &dm0,
                               std::uint64_t &dm1)
{
#if defined(__ARM_NEON)
    // Fast path: tile 16 lanes (4 NEON vectors) in registers across all edges!
    std::size_t s = 0;
    for (; s + 16 <= L_pad; s += 16)
    {
        uint32x4_t w0 = vld1q_u32(dst_w + s);
        uint32x4_t w1 = vld1q_u32(dst_w + s + 4);
        uint32x4_t w2 = vld1q_u32(dst_w + s + 8);
        uint32x4_t w3 = vld1q_u32(dst_w + s + 12);
        uint32x4_t d0 = vld1q_u32(dst_d + s);
        uint32x4_t d1 = vld1q_u32(dst_d + s + 4);
        uint32x4_t d2 = vld1q_u32(dst_d + s + 8);
        uint32x4_t d3 = vld1q_u32(dst_d + s + 12);

        for (std::uint32_t e = eb; e < ee; ++e)
        {
            const std::uint32_t v = edges[e].target;
            const std::uint64_t m0 = all_mask[v * 2];
            const std::uint64_t m1 = all_mask[v * 2 + 1];
            if ((m0 | m1) == 0)
                continue;
            dm0 |= m0;
            dm1 |= m1;
            const std::uint32_t *__restrict sw = all_w + std::size_t{v} * L_pad + s;
            const std::uint32_t *__restrict sd = all_d + std::size_t{v} * L_pad + s;
            const uint32x4_t vew = vdupq_n_u32(edges[e].w);
            const uint32x4_t ved = vdupq_n_u32(edges[e].d);

            {
                const uint32x4_t wc = vaddq_u32(vld1q_u32(sw), vew);
                const uint32x4_t dc = vaddq_u32(vld1q_u32(sd), ved);
                const uint32x4_t tk =
                    vorrq_u32(vcltq_u32(wc, w0), vandq_u32(vceqq_u32(wc, w0), vcltq_u32(dc, d0)));
                w0 = vbslq_u32(tk, wc, w0);
                d0 = vbslq_u32(tk, dc, d0);
            }
            {
                const uint32x4_t wc = vaddq_u32(vld1q_u32(sw + 4), vew);
                const uint32x4_t dc = vaddq_u32(vld1q_u32(sd + 4), ved);
                const uint32x4_t tk =
                    vorrq_u32(vcltq_u32(wc, w1), vandq_u32(vceqq_u32(wc, w1), vcltq_u32(dc, d1)));
                w1 = vbslq_u32(tk, wc, w1);
                d1 = vbslq_u32(tk, dc, d1);
            }
            {
                const uint32x4_t wc = vaddq_u32(vld1q_u32(sw + 8), vew);
                const uint32x4_t dc = vaddq_u32(vld1q_u32(sd + 8), ved);
                const uint32x4_t tk =
                    vorrq_u32(vcltq_u32(wc, w2), vandq_u32(vceqq_u32(wc, w2), vcltq_u32(dc, d2)));
                w2 = vbslq_u32(tk, wc, w2);
                d2 = vbslq_u32(tk, dc, d2);
            }
            {
                const uint32x4_t wc = vaddq_u32(vld1q_u32(sw + 12), vew);
                const uint32x4_t dc = vaddq_u32(vld1q_u32(sd + 12), ved);
                const uint32x4_t tk =
                    vorrq_u32(vcltq_u32(wc, w3), vandq_u32(vceqq_u32(wc, w3), vcltq_u32(dc, d3)));
                w3 = vbslq_u32(tk, wc, w3);
                d3 = vbslq_u32(tk, dc, d3);
            }
        }
        vst1q_u32(dst_w + s, w0);
        vst1q_u32(dst_w + s + 4, w1);
        vst1q_u32(dst_w + s + 8, w2);
        vst1q_u32(dst_w + s + 12, w3);
        vst1q_u32(dst_d + s, d0);
        vst1q_u32(dst_d + s + 4, d1);
        vst1q_u32(dst_d + s + 8, d2);
        vst1q_u32(dst_d + s + 12, d3);
    }
    // Remainder 4-lane chunks
    for (; s < L_pad; s += 4)
    {
        uint32x4_t w0 = vld1q_u32(dst_w + s);
        uint32x4_t d0 = vld1q_u32(dst_d + s);
        for (std::uint32_t e = eb; e < ee; ++e)
        {
            const std::uint32_t v = edges[e].target;
            const std::uint64_t m0 = all_mask[v * 2];
            const std::uint64_t m1 = all_mask[v * 2 + 1];
            if ((m0 | m1) == 0)
                continue;
            dm0 |= m0;
            dm1 |= m1;
            const uint32x4_t wc =
                vaddq_u32(vld1q_u32(all_w + std::size_t{v} * L_pad + s), vdupq_n_u32(edges[e].w));
            const uint32x4_t dc =
                vaddq_u32(vld1q_u32(all_d + std::size_t{v} * L_pad + s), vdupq_n_u32(edges[e].d));
            const uint32x4_t tk =
                vorrq_u32(vcltq_u32(wc, w0), vandq_u32(vceqq_u32(wc, w0), vcltq_u32(dc, d0)));
            w0 = vbslq_u32(tk, wc, w0);
            d0 = vbslq_u32(tk, dc, d0);
        }
        vst1q_u32(dst_w + s, w0);
        vst1q_u32(dst_d + s, d0);
    }
#else
    for (std::uint32_t e = eb; e < ee; ++e)
    {
        const std::uint32_t v = edges[e].target;
        const std::uint64_t m0 = all_mask[v * 2];
        const std::uint64_t m1 = all_mask[v * 2 + 1];
        if ((m0 | m1) == 0)
            continue;
        dm0 |= m0;
        dm1 |= m1;
        const std::uint32_t *sw = all_w + std::size_t{v} * L_pad;
        const std::uint32_t *sd = all_d + std::size_t{v} * L_pad;
        relaxDenseDuration(dst_w, dst_d, sw, sd, edges[e].w, edges[e].d, L_pad);
    }
#endif
}

template <bool Transposed>
bool runBatchedRPHAST(const DataFacade<ch::Algorithm> &facade,
                      const std::vector<PhantomNodeCandidates> &candidates_list,
                      const std::vector<std::size_t> &source_indices,
                      const std::vector<std::size_t> &target_indices,
                      BatchedResult &result)
{
    const std::size_t S = source_indices.size();
    const std::size_t T = target_indices.size();
    const std::size_t A_count = Transposed ? T : S;
    const std::size_t B_count = Transposed ? S : T;

    std::vector<Seed> a_seeds, b_seeds;
    a_seeds.reserve(A_count * 2);
    b_seeds.reserve(B_count * 2);

    std::vector<std::int64_t> max_a_app(A_count, 0);
    std::vector<std::int64_t> max_b_app(B_count, 0);

    auto collectSources = [&](std::vector<Seed> &out, std::vector<std::int64_t> &max_app) -> bool
    {
        for (std::uint32_t s = 0; s < S; ++s)
        {
            for (const auto &pn : candidates_list[source_indices[s]])
            {
                const auto app = static_cast<std::int64_t>(static_cast<int>(pn.approach_weight));
                if (app > max_app[s])
                    max_app[s] = app;
                if (pn.IsValidForwardSource())
                {
                    const auto w =
                        static_cast<std::int64_t>(static_cast<int>(pn.GetForwardWeightAsSource()));
                    const auto d = static_cast<std::int64_t>(
                        static_cast<int>(pn.GetForwardDurationAsSource()));
                    if (out.size() == MAX_SIDE_SEEDS || !canEncodeSeed(w, d))
                        return false;
                    out.push_back({pn.forward_segment_id.id, s, w, d, app});
                }
                if (pn.IsValidReverseSource())
                {
                    const auto w =
                        static_cast<std::int64_t>(static_cast<int>(pn.GetReverseWeightAsSource()));
                    const auto d = static_cast<std::int64_t>(
                        static_cast<int>(pn.GetReverseDurationAsSource()));
                    if (out.size() == MAX_SIDE_SEEDS || !canEncodeSeed(w, d))
                        return false;
                    out.push_back({pn.reverse_segment_id.id, s, w, d, app});
                }
            }
        }
        return true;
    };

    auto collectTargets = [&](std::vector<Seed> &out, std::vector<std::int64_t> &max_app) -> bool
    {
        for (std::uint32_t t = 0; t < T; ++t)
        {
            for (const auto &pn : candidates_list[target_indices[t]])
            {
                const auto app = static_cast<std::int64_t>(static_cast<int>(pn.approach_weight));
                if (app > max_app[t])
                    max_app[t] = app;
                if (pn.IsValidForwardTarget())
                {
                    const auto w =
                        static_cast<std::int64_t>(static_cast<int>(pn.GetForwardWeightAsTarget()));
                    const auto d = static_cast<std::int64_t>(
                        static_cast<int>(pn.GetForwardDurationAsTarget()));
                    if (out.size() == MAX_SIDE_SEEDS || !canEncodeSeed(w, d))
                        return false;
                    out.push_back({pn.forward_segment_id.id, t, w, d, app});
                }
                if (pn.IsValidReverseTarget())
                {
                    const auto w =
                        static_cast<std::int64_t>(static_cast<int>(pn.GetReverseWeightAsTarget()));
                    const auto d = static_cast<std::int64_t>(
                        static_cast<int>(pn.GetReverseDurationAsTarget()));
                    if (out.size() == MAX_SIDE_SEEDS || !canEncodeSeed(w, d))
                        return false;
                    out.push_back({pn.reverse_segment_id.id, t, w, d, app});
                }
            }
        }
        return true;
    };

    if constexpr (!Transposed)
    {
        if (!collectSources(a_seeds, max_a_app) || !collectTargets(b_seeds, max_b_app))
            return false;
    }
    else
    {
        if (!collectTargets(a_seeds, max_a_app) || !collectSources(b_seeds, max_b_app))
            return false;
    }

    Workspace ws;

    // Single-pass mmap scan per unique node in U_A \cup U_B!
    auto ensureScanned = [&](std::uint32_t uid) -> bool
    {
        if (ws.nodes[uid].flags & 1U)
            return true;
        ws.nodes[uid].flags |= 1U;
        const NodeID orig = ws.nodes[uid].orig;
        const auto fb = static_cast<std::uint32_t>(ws.fwd_edges.size());
        const auto bb = static_cast<std::uint32_t>(ws.bwd_edges.size());
        for (const EdgeID e : facade.GetAdjacentEdgeRange(orig))
        {
            const NodeID v = facade.GetTarget(e);
            if (v == orig)
                continue;
            const auto &d = facade.GetEdgeData(e);
            if (!d.forward && !d.backward)
                continue;
            const unsigned arc_count = unsigned(d.forward) + unsigned(d.backward);
            if (arc_count > MAX_UNION_ARCS - ws.fwd_edges.size() - ws.bwd_edges.size())
                return false;
            const int w = static_cast<int>(d.weight);
            const int dur = static_cast<int>(d.duration);
            if (w < 0 || w > MAX_SAFE_EDGE || dur < 0 || dur > MAX_SAFE_EDGE)
                return false;
            const auto vid = ws.getUid(v);
            if (vid == SPECIAL_NODEID)
                return false;
            const auto uw = static_cast<std::uint32_t>(w);
            const auto ud = static_cast<std::uint32_t>(dur);
            if (d.forward)
                ws.fwd_edges.push_back({vid, uw, ud});
            if (d.backward)
                ws.bwd_edges.push_back({vid, uw, ud});
        }
        auto &un = ws.nodes[uid];
        un.fwd_begin = fb;
        un.fwd_end = static_cast<std::uint32_t>(ws.fwd_edges.size());
        un.bwd_begin = bb;
        un.bwd_end = static_cast<std::uint32_t>(ws.bwd_edges.size());
        return true;
    };

    const auto upRange = [&](std::uint32_t uid) -> std::pair<std::uint32_t, std::uint32_t>
    {
        const auto &un = ws.nodes[uid];
        return Transposed ? std::pair{un.bwd_begin, un.bwd_end}
                          : std::pair{un.fwd_begin, un.fwd_end};
    };
    const auto dnRange = [&](std::uint32_t uid) -> std::pair<std::uint32_t, std::uint32_t>
    {
        const auto &un = ws.nodes[uid];
        return Transposed ? std::pair{un.fwd_begin, un.fwd_end}
                          : std::pair{un.bwd_begin, un.bwd_end};
    };
    const auto &up_edges = Transposed ? ws.bwd_edges : ws.fwd_edges;
    const auto &dn_edges = Transposed ? ws.fwd_edges : ws.bwd_edges;

    // BFS for U_A (up-DAG)
    for (auto &sd : a_seeds)
    {
        const auto uid = ws.getUid(sd.node);
        if (uid == SPECIAL_NODEID)
            return false;
        sd.union_id = uid;
        if ((ws.nodes[uid].flags & 2U) == 0)
        {
            ws.nodes[uid].flags |= 2U;
            ws.q_up.push_back(uid);
        }
    }
    for (std::size_t qi = 0; qi < ws.q_up.size(); ++qi)
    {
        const std::uint32_t uid = ws.q_up[qi];
        if (!ensureScanned(uid))
            return false;
        const auto [eb, ee] = upRange(uid);
        for (std::uint32_t e = eb; e < ee; ++e)
        {
            const std::uint32_t vid = up_edges[e].target;
            ++ws.nodes[vid].up_indeg;
            if ((ws.nodes[vid].flags & 2U) == 0)
            {
                ws.nodes[vid].flags |= 2U;
                ws.q_up.push_back(vid);
            }
        }
    }

    // BFS for U_B (dn-DAG) — reuses already-scanned edges for all shared nodes!
    for (auto &bd : b_seeds)
    {
        const auto uid = ws.getUid(bd.node);
        if (uid == SPECIAL_NODEID)
            return false;
        bd.union_id = uid;
        if ((ws.nodes[uid].flags & 4U) == 0)
        {
            ws.nodes[uid].flags |= 4U;
            ws.q_dn.push_back(uid);
        }
    }
    for (std::size_t qi = 0; qi < ws.q_dn.size(); ++qi)
    {
        const std::uint32_t uid = ws.q_dn[qi];
        if (!ensureScanned(uid))
            return false;
        const auto [eb, ee] = dnRange(uid);
        for (std::uint32_t e = eb; e < ee; ++e)
        {
            const std::uint32_t vid = dn_edges[e].target;
            ++ws.nodes[vid].dn_indeg;
            if ((ws.nodes[vid].flags & 4U) == 0)
            {
                ws.nodes[vid].flags |= 4U;
                ws.q_dn.push_back(vid);
            }
        }
    }

    // Kahn's topological sort on U_A
    ws.up_order.reserve(ws.q_up.size());
    for (const std::uint32_t uid : ws.q_up)
        if (ws.nodes[uid].up_indeg == 0)
            ws.up_order.push_back(uid);
    for (std::size_t qi = 0; qi < ws.up_order.size(); ++qi)
    {
        const std::uint32_t uid = ws.up_order[qi];
        const auto [eb, ee] = upRange(uid);
        for (std::uint32_t e = eb; e < ee; ++e)
        {
            const std::uint32_t vid = up_edges[e].target;
            if (--ws.nodes[vid].up_indeg == 0)
                ws.up_order.push_back(vid);
        }
    }
    if (ws.up_order.size() != ws.q_up.size())
        return false; // cycle guard

    // Kahn's topological sort on U_B
    ws.dn_order.reserve(ws.q_dn.size());
    for (const std::uint32_t uid : ws.q_dn)
        if (ws.nodes[uid].dn_indeg == 0)
            ws.dn_order.push_back(uid);
    for (std::size_t qi = 0; qi < ws.dn_order.size(); ++qi)
    {
        const std::uint32_t uid = ws.dn_order[qi];
        const auto [eb, ee] = dnRange(uid);
        for (std::uint32_t e = eb; e < ee; ++e)
        {
            const std::uint32_t vid = dn_edges[e].target;
            if (--ws.nodes[vid].dn_indeg == 0)
                ws.dn_order.push_back(vid);
        }
    }
    if (ws.dn_order.size() != ws.q_dn.size())
        return false; // cycle guard

    const std::size_t n_union = ws.nodes.size();
    const auto tile_lanes = std::min(MAX_TILE, A_count);
    const auto padded_lanes = (tile_lanes + 3) & ~std::size_t{3};
    const auto cells = S * T;
    const auto scratch_bytes =
        ws.graphBytes() + (a_seeds.capacity() + b_seeds.capacity()) * sizeof(Seed) +
        (max_a_app.capacity() + max_b_app.capacity()) * sizeof(std::int64_t) +
        a_seeds.size() * sizeof(std::pair<unsigned, unsigned>) +
        n_union * (sizeof(PathBound) + 2 * sizeof(std::uint64_t)) +
        2 * (n_union * padded_lanes + tile_lanes * B_count) * sizeof(std::uint32_t);
    // Allow room for the result and its lazily allocated fallback mask as well as the sweeps.
    if (scratch_bytes >= MAX_BATCH_BYTES ||
        cells > (MAX_BATCH_BYTES - scratch_bytes) / (sizeof(EdgeDuration) + sizeof(bool)))
        return false;

    {
        // Bound every seeded prefix before the tiled sweeps. Weight and duration need
        // independent bounds: the cheapest path need not have the shortest duration.
        std::vector<PathBound> path_bounds(n_union);
        for (const auto &seed : a_seeds)
            path_bounds[seed.union_id].include(static_cast<unsigned>(seed.w + BIAS),
                                               static_cast<unsigned>(seed.d + BIAS));

        for (const auto uid : ws.up_order)
        {
            const auto [begin, end] = upRange(uid);
            for (auto e = begin; e < end; ++e)
            {
                const auto &edge = up_edges[e];
                if (!path_bounds[uid].tryExtendTo(path_bounds[edge.target], edge))
                    return false;
            }
        }
        // The downward sweep starts with the bounds from the upward sweep and traverses
        // the target DAG backwards. The final target offsets are checked separately in int64_t.
        for (auto it = ws.dn_order.rbegin(); it != ws.dn_order.rend(); ++it)
        {
            const auto uid = *it;
            const auto [begin, end] = dnRange(uid);
            for (auto e = begin; e < end; ++e)
            {
                const auto &edge = dn_edges[e];
                if (!path_bounds[edge.target].tryExtendTo(path_bounds[uid], edge))
                    return false;
            }
        }
    }

    result.Durations.assign(cells, MAXIMAL_EDGE_DURATION);

    // Let stock CH handle backwards same-node pairs, including ties from rounded weights.
    std::vector<std::pair<unsigned, unsigned>> a_by_node;
    a_by_node.reserve(a_seeds.size());
    for (std::uint32_t ai = 0; ai < a_seeds.size(); ++ai)
        a_by_node.emplace_back(a_seeds[ai].union_id, ai);
    std::sort(a_by_node.begin(), a_by_node.end());
    for (const auto &bd : b_seeds)
    {
        auto it = std::lower_bound(
            a_by_node.begin(), a_by_node.end(), std::pair<unsigned, unsigned>{bd.union_id, 0});
        for (; it != a_by_node.end() && it->first == bd.union_id; ++it)
        {
            const auto &ad = a_seeds[it->second];
            const auto graph_weight = (ad.w + bd.w) - (ad.app + bd.app);
            if (graph_weight > 0)
                continue;

            const auto s = Transposed ? bd.idx : ad.idx;
            const auto t = Transposed ? ad.idx : bd.idx;
            const auto source = source_indices[s];
            const auto target = target_indices[t];
            if (graph_weight < 0 ||
                (source != target &&
                 isSourceDownstream(ad.node, candidates_list[source], candidates_list[target])))
                result.markFallback(s * T + t);
        }
    }

    std::vector<std::uint32_t> best_w(tile_lanes * B_count);
    std::vector<std::uint32_t> best_d(tile_lanes * B_count);

    std::uint32_t act[16];

    // Tile over A_count in blocks of MAX_TILE (128)
    for (std::size_t a_base = 0; a_base < A_count; a_base += MAX_TILE)
    {
        const std::size_t L = std::min(MAX_TILE, A_count - a_base);
        const std::size_t L_pad = (L + 3) & ~std::size_t{3};
        const std::size_t a_end = a_base + L;

        ws.dist_w.assign(n_union * L_pad, INF_U32);
        ws.dist_d.assign(n_union * L_pad, INF_U32);
        ws.mask.assign(n_union * 2, 0ULL);

        for (const auto &sd : a_seeds)
        {
            if (sd.idx < a_base || sd.idx >= a_end)
                continue;
            const std::size_t lane = sd.idx - a_base;
            const std::uint32_t uid = sd.union_id;
            const auto sw = static_cast<std::uint32_t>(sd.w + BIAS);
            const auto sdur = static_cast<std::uint32_t>(sd.d + BIAS);
            auto &cw = ws.dist_w[std::size_t{uid} * L_pad + lane];
            auto &cd = ws.dist_d[std::size_t{uid} * L_pad + lane];
            if (sw < cw || (sw == cw && sdur < cd))
            {
                cw = sw;
                cd = sdur;
            }
            ws.mask[std::size_t{uid} * 2 + (lane >> 6)] |= (1ULL << (lane & 63));
        }

        // Phase B: Bottom-up sweep along up_order
        for (const std::uint32_t uid : ws.up_order)
        {
            const std::uint64_t m0 = ws.mask[std::size_t{uid} * 2];
            const std::uint64_t m1 = ws.mask[std::size_t{uid} * 2 + 1];
            const unsigned pop = static_cast<unsigned>(std::popcount(m0) + std::popcount(m1));
            if (pop == 0)
                continue;

            const auto [eb, ee] = upRange(uid);
            if (eb == ee)
                continue;
            const std::uint32_t *__restrict sw = ws.dist_w.data() + std::size_t{uid} * L_pad;
            const std::uint32_t *__restrict sd = ws.dist_d.data() + std::size_t{uid} * L_pad;

            if (pop <= 8)
            {
                unsigned k = 0;
                std::uint64_t t0 = m0, t1 = m1;
                while (t0)
                {
                    act[k++] = static_cast<std::uint32_t>(std::countr_zero(t0));
                    t0 &= t0 - 1;
                }
                while (t1)
                {
                    act[k++] = 64U + static_cast<std::uint32_t>(std::countr_zero(t1));
                    t1 &= t1 - 1;
                }
                for (std::uint32_t e = eb; e < ee; ++e)
                {
                    const std::uint32_t vid = up_edges[e].target;
                    const std::uint32_t ew = up_edges[e].w;
                    const std::uint32_t ed = up_edges[e].d;
                    ws.mask[std::size_t{vid} * 2] |= m0;
                    ws.mask[std::size_t{vid} * 2 + 1] |= m1;
                    std::uint32_t *__restrict dw = ws.dist_w.data() + std::size_t{vid} * L_pad;
                    std::uint32_t *__restrict dd = ws.dist_d.data() + std::size_t{vid} * L_pad;
                    for (unsigned a = 0; a < k; ++a)
                    {
                        const auto lane = act[a];
                        const std::uint32_t wc = sw[lane] + ew;
                        const std::uint32_t dc = sd[lane] + ed;
                        if (wc < dw[lane] || (wc == dw[lane] && dc < dd[lane]))
                        {
                            dw[lane] = wc;
                            dd[lane] = dc;
                        }
                    }
                }
            }
            else
            {
                for (std::uint32_t e = eb; e < ee; ++e)
                {
                    const std::uint32_t vid = up_edges[e].target;
                    const std::uint32_t ew = up_edges[e].w;
                    const std::uint32_t ed = up_edges[e].d;
                    ws.mask[std::size_t{vid} * 2] |= m0;
                    ws.mask[std::size_t{vid} * 2 + 1] |= m1;
                    std::uint32_t *__restrict dw = ws.dist_w.data() + std::size_t{vid} * L_pad;
                    std::uint32_t *__restrict dd = ws.dist_d.data() + std::size_t{vid} * L_pad;
                    relaxDenseDuration(dw, dd, sw, sd, ew, ed, L_pad);
                }
            }
        }

        // Phase C: Top-down register-tiled NEON sweep along REVERSE dn_order (in-place on shared
        // buffer!)
        for (std::size_t di = ws.dn_order.size(); di-- > 0;)
        {
            const std::uint32_t uid = ws.dn_order[di];
            const auto [eb, ee] = dnRange(uid);
            if (eb == ee)
                continue;
            std::uint64_t dm0 = ws.mask[std::size_t{uid} * 2];
            std::uint64_t dm1 = ws.mask[std::size_t{uid} * 2 + 1];
            std::uint32_t *__restrict dw = ws.dist_w.data() + std::size_t{uid} * L_pad;
            std::uint32_t *__restrict dd = ws.dist_d.data() + std::size_t{uid} * L_pad;
            sweepDownNodeTiled(dw,
                               dd,
                               ws.dist_w.data(),
                               ws.dist_d.data(),
                               ws.mask.data(),
                               dn_edges.data(),
                               eb,
                               ee,
                               L_pad,
                               dm0,
                               dm1);
            ws.mask[std::size_t{uid} * 2] = dm0;
            ws.mask[std::size_t{uid} * 2 + 1] = dm1;
        }

        // Phase D: Combine B seed offsets into tile results
        std::fill(best_w.begin(), best_w.begin() + L * B_count, INF_U32);
        std::fill(best_d.begin(), best_d.begin() + L * B_count, INF_U32);
        for (const auto &bd : b_seeds)
        {
            const std::uint32_t uid = bd.union_id;
            if ((ws.mask[std::size_t{uid} * 2] | ws.mask[std::size_t{uid} * 2 + 1]) == 0)
                continue;
            const std::uint32_t *__restrict rw = ws.dist_w.data() + std::size_t{uid} * L_pad;
            const std::uint32_t *__restrict rd = ws.dist_d.data() + std::size_t{uid} * L_pad;
            const std::int64_t bw = bd.w;
            const std::int64_t bdur = bd.d;
            const std::uint32_t b_idx = bd.idx;
            for (std::size_t lane = 0; lane < L; ++lane)
            {
                if (rw[lane] >= INF_U32)
                    continue;
                const std::int64_t w = static_cast<std::int64_t>(rw[lane]) - BIAS + bw;
                const std::int64_t d = static_cast<std::int64_t>(rd[lane]) - BIAS + bdur;
                if (!canEncodeSeed(w, d))
                    return false;
                const auto ew = static_cast<std::uint32_t>(w + BIAS);
                const auto ed = static_cast<std::uint32_t>(d + BIAS);
                const std::size_t pos = lane * B_count + b_idx;
                if (ew < best_w[pos] || (ew == best_w[pos] && ed < best_d[pos]))
                {
                    best_w[pos] = ew;
                    best_d[pos] = ed;
                }
            }
        }

        for (std::size_t lane = 0; lane < L; ++lane)
        {
            const std::uint32_t a_idx = static_cast<std::uint32_t>(a_base + lane);
            const std::int64_t a_app = max_a_app[a_idx];
            for (std::uint32_t b_idx = 0; b_idx < B_count; ++b_idx)
            {
                const std::size_t pos = lane * B_count + b_idx;
                if (best_w[pos] >= INF_U32)
                    continue;
                const std::int64_t w = static_cast<std::int64_t>(best_w[pos]) - BIAS;
                const std::uint32_t s = Transposed ? b_idx : a_idx;
                const std::uint32_t t = Transposed ? a_idx : b_idx;
                if (w < a_app + max_b_app[b_idx])
                {
                    result.markFallback(s * T + t);
                    continue;
                }
                const std::int64_t d = static_cast<std::int64_t>(best_d[pos]) - BIAS;
                result.Durations[s * T + t] =
                    EdgeDuration{static_cast<EdgeDuration::value_type>(d)};
            }
        }
    }

    return true;
}

} // namespace

std::optional<std::vector<EdgeDuration>>
tryBatchedTable(SearchEngineData<Algorithm> &working,
                const DataFacade<Algorithm> &facade,
                const std::vector<PhantomNodeCandidates> &candidates,
                const std::vector<std::size_t> &sources,
                const std::vector<std::size_t> &targets)
{
    if (sources.empty() || targets.empty() || (sources.size() == 1 && targets.size() == 1) ||
        sources.size() > MAX_SIDE_ENDPOINTS || targets.size() > MAX_SIDE_ENDPOINTS ||
        sources.size() > MAX_BATCH_BYTES / sizeof(EdgeDuration) / targets.size())
        return std::nullopt;

    BatchedResult result;
    const bool ok = targets.size() < sources.size()
                        ? runBatchedRPHAST<true>(facade, candidates, sources, targets, result)
                        : runBatchedRPHAST<false>(facade, candidates, sources, targets, result);
    if (!ok)
        return std::nullopt;

    // Batched scratch has been released before calling stock CH for any individual cells.
    if (!result.FallbackCells.empty())
    {
        std::vector<std::size_t> one_s(1), one_t(1);
        for (std::size_t cell = 0; cell < result.FallbackCells.size(); ++cell)
        {
            if (!result.FallbackCells[cell])
                continue;
            one_s[0] = sources[cell / targets.size()];
            one_t[0] = targets[cell % targets.size()];
            auto durations =
                manyToManySearch(working, facade, candidates, one_s, one_t, false).first;
            result.Durations[cell] = durations[0];
        }
    }
    return std::move(result.Durations);
}
} // namespace osrm::engine::routing_algorithms::ch
