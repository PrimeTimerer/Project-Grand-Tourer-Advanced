#ifndef GT6_OWNER_AUX_0192_H
#define GT6_OWNER_AUX_0192_H
/* Private to owner_trace. A single in-flight sample per host thread:
 * migration or prefetch interleaving can lose evidence, never validate it.
 * No borrowed LS pointer survives the completion callback. */
struct Aux192 {
    uint64_t run, get, gen, dma, m_seq, e_seq;
    uint32_t spu, image, overlay, j, m, e, j_lsa, m_lsa, e_lsa;
    uint16_t index;
    uint8_t matrix[48], value[8];

    void begin(uint64_t rid, const LsGetSlot& slot, const uint8_t* data)
    {
        *this = {};
        if (!rid || !data || !slot.j_gen_at_get || !slot.get_gen || !slot.dma_seq ||
            !slot.ea || slot.ea > UINT32_MAX - 95u || slot.lsa > SPU_LS_SIZE - 96u) return;
        run = rid; get = slot.get_gen; gen = slot.j_gen_at_get; dma = slot.dma_seq;
        spu = slot.spu; image = slot.image_id; overlay = slot.overlay_id;
        j = slot.ea; j_lsa = slot.lsa;
        m = read_be32(data + 0x24);
        index = read_be16(data + 0x3a);
        if (!m || m > UINT32_MAX - 47u) run = 0;
    }
    void complete(uint32_t id, uint32_t img, uint32_t ov, uint32_t ls, uint32_t ea,
                  uint32_t length, const uint8_t* data, std::atomic<uint64_t>& seq)
    {
        if (!run || !length) return;
        const uint64_t end = uint64_t(ls) + length;
        const auto overlap = [ls, end](uint32_t a, uint32_t n) {
            return uint64_t(a) + n > ls && end > a;
        };
        if (spu != id || image != img || overlay != ov || end > SPU_LS_SIZE ||
            !data || uint64_t(ea) + length > UINT64_C(0x100000000) ||
            overlap(j_lsa, 96) || (m_seq && overlap(m_lsa, 48)) ||
            (e_seq && overlap(e_lsa, 8))) {
            run = 0;
            return;
        }
        if (ea == m && length == 48) {
            if (m_seq) { run = 0; return; }
            const uint32_t base = read_be32(data + 8);
            const uint64_t target = uint64_t(base) + 8ull * index;
            if (!base || target > UINT32_MAX - 7u || (target & 7u)) { run = 0; return; }
            m_seq = seq.fetch_add(1, std::memory_order_relaxed);
            m_lsa = ls; e = uint32_t(target);
            std::memcpy(matrix, data, sizeof matrix);
        } else if (m_seq && ea <= e && length >= 8 && uint64_t(e) - ea <= length - 8u) {
            if (e_seq || !((length == 8 && !(ls & 7u)) ||
                (length == 16 && !((ea | ls) & 15u)))) { run = 0; return; }
            e_seq = seq.fetch_add(1, std::memory_order_relaxed);
            e_lsa = ls + (e - ea);
            std::memcpy(value, data + (e - ea), sizeof value);
        }
    }
    bool take(uint64_t rid, const LsGetSlot& slot, uint32_t expected, const uint8_t* live,
              const uint8_t* m_bytes, uint8_t* out)
    {
        const bool same = run && rid == run && slot.spu == spu && slot.image_id == image &&
            slot.overlay_id == overlay && slot.get_gen == get && slot.j_gen_at_get == gen &&
            slot.lsa == j_lsa && slot.ea == j && slot.dma_seq == dma && dma < m_seq &&
            m_seq < e_seq && expected == e && live && m_bytes && out &&
            !std::memcmp(live + m_lsa, matrix, sizeof matrix) &&
            !std::memcmp(m_bytes, matrix, sizeof matrix) &&
            !std::memcmp(live + e_lsa, value, sizeof value);
        run = 0;
        if (same) std::memcpy(out, value, sizeof value);
        return same;
    }
};

static bool same_projection192(const uint8_t* a, const uint8_t* b, bool world)
{
    /* Only x, y and w of each column feed this projection. Depth coefficient
     * and user metadata cannot waive any ownership, pass or edge check. */
    if (std::memcmp(a + 64, b + 64, 12)) return false;
    if (!world) return true;
    __m128i diff = _mm_setzero_si128();
    for (unsigned i = 0; i < 64; i += 16) {
        const auto x = _mm_loadu_si128(reinterpret_cast<const __m128i*>(a + i));
        const auto y = _mm_loadu_si128(reinterpret_cast<const __m128i*>(b + i));
        diff = _mm_or_si128(diff, _mm_xor_si128(x, y));
    }
    return (_mm_movemask_epi8(_mm_cmpeq_epi8(diff, _mm_setzero_si128())) & 0xf0ff) == 0xf0ff;
}
#endif
