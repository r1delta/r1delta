// Origin: C:\Users\r3muxd\tmp\r2port\bspdown. Bundled in r1delta under GPL-3.0.
// Rule 3: tricoll bevel stream, R2 (11 bit entries) -> R1 (10 bit entries).
//
// This is the inverse of convertTricoll() in bsp_regen/src/tricoll.hpp (GPL-3.0,
// the BitReader / write11Bit helpers there are the model for the bit layout).
//
// Stream layout, per tricoll header (all little endian, entries are packed LSB
// first into 32 bit words):
//   * the header's stream holds num_bevel_indices entries;
//   * triangle k of the header has a start entry (lump 0x60) and a 4 bit bevel
//     count in bits 24..27 of its triangle word (lump 0x42);
//   * count 0..14: that many entries follow at the start entry;
//   * count 15: an "extended" run. Two entries hold a 20 bit value
//     data = e0 | (e1 << 11) in R2 (data = r0 | (r1 << 10) in R1), with
//     count = data & 0x7F and header = data >> 7, followed by `count` entries.
//     Runs repeat until header == this header's index or count == 0.
//   * the stream of header i occupies (n*bits + 31) / 32 words, headers are
//     stored back to back (first_bevel_index counts words).
// R1 limits that make some R2 input unconvertible: entries are 10 bits (<1024),
// a triangle index inside a header is 10 bits (<=1024 triangles per header),
// and the extended header index is 13 bits (<8192).
#include "tier0/platform.h"
#include "bsp_convert_internal.h"

#include <algorithm>

namespace bspdown {
namespace detail {

namespace {

struct Reader11 {
    const uint32* w;
    size_t words;
    // entry index relative to the stream start; caller guarantees the range.
    uint32 get(size_t entry) const {
        size_t bit = entry * 11;
        size_t i = bit >> 5;
        unsigned o = (unsigned)(bit & 31);
        uint64 v = w[i];
        if (o + 11 > 32) v |= (uint64)w[i + 1] << 32;
        return (uint32)((v >> o) & 0x7FF);
    }
};

inline void put10(uint32* w, size_t entry, uint32 value) {
    size_t bit = entry * 10;
    size_t i = bit >> 5;
    unsigned o = (unsigned)(bit & 31);
    uint64 v = w[i];
    if (o + 10 > 32) v |= (uint64)w[i + 1] << 32;
    v &= ~((uint64)0x3FF << o);
    v |= (uint64)(value & 0x3FF) << o;
    w[i] = (uint32)v;
    if (o + 10 > 32) w[i + 1] = (uint32)(v >> 32);
}

// Distinct (start, count) pairs of a header's triangles, count = max over the triangles sharing a start.
void startPairs(const TricollHeader& h, const std::vector<uint32>& tris, const std::vector<uint16>& starts,
                std::vector<std::pair<uint16, uint16>>& st) {
    st.clear();
    for (uint32 k = 0; k < h.numTriangles; k++) {
        uint16 s = starts[h.firstTriangle + k];
        uint16 cnt = (uint16)((tris[h.firstTriangle + k] >> 24) & 0xF);
        st.emplace_back(s, cnt);
    }
    std::sort(st.begin(), st.end());
    size_t u = 0;
    for (size_t k = 0; k < st.size(); k++) {
        if (u && st[u - 1].first == st[k].first) {
            st[u - 1].second = std::max(st[u - 1].second, st[k].second);
        } else {
            st[u++] = st[k];
        }
    }
    st.resize(u);
}

constexpr uint32 kMaxExtendedHeader = 8192;  // R1: 13 bit header field of an extended bevel record

// One extended bevel chain of a triangle start: the runs {count, header} up to the one that names the header itself.
struct Chain {
    uint32 start = 0;      // entry position of the first record
    uint32 selfPos = 0;    // entry position of the header's own run (after its record), when the chain reaches it
    uint32 selfCount = 0;  // entries of that run
    bool hasSelf = false;
};

struct HeaderChains {
    std::vector<Chain> list;      // ascending by start
    std::vector<uint32> refs;   // headers other than itself that the chains name, one entry per run
    bool endsOnSelf = false;      // some chain ends on a record naming the header itself
};

// Walks every extended bevel chain of header i. Silent: the conversion proper reports malformed data.
void scanChains(size_t i, const TricollHeader& h, const std::vector<uint32>& tris, const std::vector<uint16>& starts,
                const std::vector<uint32>& inW, HeaderChains& out, std::vector<std::pair<uint16, uint16>>& st) {
    const uint32 n = h.numBevelIndices;
    if (n == 0 || (uint64)h.firstTriangle + h.numTriangles > tris.size()) return;
    const size_t inWords = ((size_t)n * 11 + 31) / 32;
    if ((uint64)h.firstBevelIndex + inWords > inW.size()) return;
    Reader11 rd{&inW[h.firstBevelIndex], inWords};
    startPairs(h, tris, starts, st);
    for (const auto& pr : st) {
        if (pr.second != 15) continue;
        Chain ch;
        ch.start = pr.first;
        uint32 p = pr.first;
        for (;;) {
            if ((uint64)p + 2 > n) break;
            const uint32 data = rd.get(p) | (rd.get(p + 1) << 11);
            const uint32 rc = data & 0x7F, ridx = data >> 7;
            p += 2;
            if ((uint64)p + rc > n) break;
            if (ridx == i) {
                ch.hasSelf = true;
                ch.selfPos = p;
                ch.selfCount = rc;
                out.endsOnSelf = true;
                break;
            }
            out.refs.push_back(ridx);
            p += rc;
            if (rc == 0) break;
        }
        out.list.push_back(ch);
    }
}

}  // namespace

void convertTricoll(Ctx& c) {
    std::vector<TricollHeader> hdr = view<TricollHeader>(c.lump[L_TRICOLL_HDR], "tricoll headers (0x45)");
    const Bytes& triB = c.lump[L_TRICOLL_TRIS];
    if (triB.size() % 4) throw Error("tricoll triangles (0x42): size is not a multiple of 4");
    std::vector<uint32> tris = view<uint32>(triB, "tricoll triangles (0x42)");
    std::vector<uint16> starts = view<uint16>(c.lump[L_BEVSTARTS], "tricoll bevel starts (0x60)");
    std::vector<uint32> inW = view<uint32>(c.lump[L_BEVINDICES], "tricoll bevel indices (0x61)");
    const Bytes& nodes = c.lump[L_TRICOLL_NODES];
    if (nodes.size() % 16) throw Error("tricoll nodes (0x44): size is not a multiple of 16");
    size_t nodeCount = nodes.size() / 16;
    if (starts.size() != tris.size())
        throw Error("tricoll bevel starts (0x60) has " + std::to_string(starts.size()) + " entries but triangles (0x42) has " + std::to_string(tris.size()));

    // ---- header order. R1 names the header of an extended bevel record with 13 bits and recognises the end of a
    // chain by a record naming the header itself, so every header that owns an extended chain or is named by one needs
    // an index < 8192. R2 has 15 bits; the maps with more headers than that are reordered by swaps: a needing header at
    // index >= 8192 trades places with a header below 8192 that needs no low index. Maps that already fit are untouched.
    std::vector<uint32> newToOld(hdr.size()), oldToNew(hdr.size());
    for (size_t i = 0; i < hdr.size(); i++) newToOld[i] = oldToNew[i] = (uint32)i;
    size_t nNeedLow = 0, nMoved = 0, nPrimsRenumbered = 0;
    size_t nDowngraded = 0, nDowngradedChains = 0, nDroppedRuns = 0, nDroppedOwn = 0, nDowngradeRounds = 0, nNeedFirst = 0;
    if (hdr.size() > kMaxExtendedHeader) {
        std::vector<HeaderChains> chains(hdr.size());
        std::vector<std::pair<uint16, uint16>> pairs;
        for (size_t i = 0; i < hdr.size(); i++) scanChains(i, hdr[i], tris, starts, inW, chains[i], pairs);
        std::vector<uint8> need(hdr.size(), 0), downgraded(hdr.size(), 0);
        std::vector<uint32> refCount(hdr.size());
        for (;;) {
            std::fill(refCount.begin(), refCount.end(), 0);
            for (size_t i = 0; i < hdr.size(); i++)
                if (!downgraded[i])
                    for (uint32 r : chains[i].refs)
                        if (r < refCount.size()) refCount[r]++;
            nNeedLow = 0;
            for (size_t i = 0; i < hdr.size(); i++) {
                need[i] = (!downgraded[i] && chains[i].endsOnSelf) || refCount[i] > 0;
                nNeedLow += need[i];
            }
            if (!nDowngradeRounds) nNeedFirst = nNeedLow;
            if (nNeedLow <= kMaxExtendedHeader) break;
            // Too many headers need a low index. A header whose chains end on itself needs one for that alone. Its chains
            // are cut down to the header's own bevels (at most 14, the longest run a plain record holds): the bevels
            // against other headers go, and so do the own bevels beyond 14. Headers nobody names (they free exactly one
            // index) with the fewest chains go first.
            std::vector<uint32> cand;
            for (size_t i = 0; i < hdr.size(); i++)
                if (!downgraded[i] && chains[i].endsOnSelf) cand.push_back((uint32)i);
            if (cand.empty())
                throw Error("tricoll (rule 3): " + std::to_string(nNeedLow) + " of " + std::to_string(hdr.size()) +
                            " headers are named by extended bevel records, R1 can name only " + std::to_string(kMaxExtendedHeader));
            std::sort(cand.begin(), cand.end(), [&](uint32 a, uint32 b) {
                const bool na = refCount[a] > 0, nb = refCount[b] > 0;
                if (na != nb) return !na;
                if (chains[a].list.size() != chains[b].list.size()) return chains[a].list.size() < chains[b].list.size();
                return a < b;
            });
            // Each cut is accounted at once (its own index, and the indices only it named), so no more are cut than needed.
            auto settle = [&](size_t h) {
                const uint8 now = (!downgraded[h] && chains[h].endsOnSelf) || refCount[h] > 0;
                if (now != need[h]) {
                    nNeedLow += now ? 1 : size_t(-1);
                    need[h] = now;
                }
            };
            for (size_t k = 0; k < cand.size() && nNeedLow > kMaxExtendedHeader; k++) {
                const uint32 d = cand[k];
                downgraded[d] = 1;
                settle(d);
                for (uint32 r : chains[d].refs)
                    if (r < refCount.size()) {
                        refCount[r]--;
                        settle(r);
                    }
            }
            nDowngradeRounds++;
        }
        for (size_t i = 0; i < hdr.size(); i++) {
            if (!downgraded[i]) continue;
            const HeaderChains& hc = chains[i];
            nDowngraded++;
            nDowngradedChains += hc.list.size();
            nDroppedRuns += hc.refs.size();
            for (const Chain& ch : hc.list)
                if (ch.selfCount > 14) nDroppedOwn += ch.selfCount - 14;
            for (uint32 k = 0; k < hdr[i].numTriangles; k++) {
                uint32& word = tris[hdr[i].firstTriangle + k];
                if (((word >> 24) & 0xF) != 15) continue;
                uint16& start = starts[hdr[i].firstTriangle + k];
                const auto it = std::lower_bound(hc.list.begin(), hc.list.end(), start, [](const Chain& ch, uint16 s) { return ch.start < s; });
                uint32 count = 0;
                if (it != hc.list.end() && it->start == start && it->hasSelf) {
                    start = (uint16)it->selfPos;
                    count = std::min<uint32>(it->selfCount, 14);
                }
                word = (word & ~(0xFu << 24)) | (count << 24);
            }
        }
        if (nDowngraded) {
            c.lump[L_TRICOLL_TRIS] = pack(tris);
            c.lump[L_BEVSTARTS] = pack(starts);
        }
        std::vector<uint32> high, freeLow;
        for (size_t i = 0; i < hdr.size(); i++) {
            if (need[i]) {
                if (i >= kMaxExtendedHeader) high.push_back((uint32)i);
            } else if (i < kMaxExtendedHeader) {
                freeLow.push_back((uint32)i);
            }
        }
        for (size_t k = 0; k < high.size(); k++) {
            const uint32 a = high[k], b = freeLow[k];  // freeLow cannot run out: nNeedLow <= 8192
            newToOld[b] = a;
            newToOld[a] = b;
            oldToNew[a] = b;
            oldToNew[b] = a;
        }
        nMoved = high.size();
        if (nMoved) {
            // the only other reference to a header index: type 2 words of the collision primitives (lump 0x59)
            std::vector<uint32> prims = view<uint32>(c.lump[L_CMPRIMS], "cm primitives (0x59)");
            for (uint32& w : prims) {
                if ((w >> 29) != 2) continue;
                const uint32 idx = (w >> 8) & 0x1FFFFF;
                if (idx >= hdr.size()) throw Error("tricoll (rule 3): a tricoll primitive names header " + std::to_string(idx) + " of " + std::to_string(hdr.size()));
                if (oldToNew[idx] != idx) {
                    w = (w & ~(0x1FFFFFu << 8)) | (oldToNew[idx] << 8);
                    nPrimsRenumbered++;
                }
            }
            c.lump[L_CMPRIMS] = pack(prims);
        }
    }

    std::vector<uint32> outW;
    outW.reserve(inW.size());
    uint64 entriesTotal = 0, entriesVisited = 0, extendedRuns = 0, maxEntry = 0, maxTris = 0, maxHeaderRef = 0;
    uint64 nodesNeeded = 0;
    size_t nOverTris = 0, nBadNode = 0, extOverflow = 0, extOverflowHeaders = 0, lastOverflowHeader = SIZE_MAX;
    uint32 firstOverflowHeader = 0, firstOverflowRef = 0;
    std::vector<std::pair<uint16, uint16>> st;
    std::vector<uint8> seen;
    std::vector<TricollHeader> outHdr(hdr.size());
    for (size_t ni = 0; ni < hdr.size(); ni++) outHdr[ni] = hdr[newToOld[ni]];
    for (size_t ni = 0; ni < hdr.size(); ni++) {
        const size_t i = newToOld[ni];  // the header's index in the R2 file (messages and chain ends use it)
        TricollHeader h = hdr[i];
        const uint32 n = h.numBevelIndices;
        const uint32 nt = h.numTriangles;
        maxTris = std::max<uint64>(maxTris, nt);
        if (nt > 1024) {
            c.fail("tricoll header %zu has %u triangles, R1 allows at most 1024 per header", i, nt);
            nOverTris++;
        }
        if ((uint64)h.firstTriangle + nt > tris.size()) {
            c.fail("tricoll header %zu: triangles [%u, +%u) exceed the triangle lump (%zu)", i, h.firstTriangle, nt, tris.size());
            continue;
        }
        // node count formula from the R1 loader (CollisionBSPData_LoadTriColl)
        if (nt > 3) {
            uint64 nn = (4ull * (((uint64)nt - ((nt + 3) % 6) + 5) / 2) - 4) / 3;
            nodesNeeded += nn;
            if ((uint64)h.firstNode + nn > nodeCount) {
                c.fail("tricoll header %zu: nodes [%u, +%llu) exceed the node lump (%zu)", i, h.firstNode, (unsigned long long)nn, nodeCount);
                nBadNode++;
            }
        }
        const uint32 inFirst = h.firstBevelIndex;
        h.firstBevelIndex = (uint32)outW.size();
        outHdr[ni] = h;
        if (n == 0) continue;

        const size_t inWords = ((size_t)n * 11 + 31) / 32;
        if ((uint64)inFirst + inWords > inW.size()) {
            c.fail("tricoll header %zu: bevel stream [%u, +%zu words) exceeds lump 0x61 (%zu words)", i, inFirst, inWords, inW.size());
            continue;
        }
        Reader11 rd{&inW[inFirst], inWords};
        const size_t outWords = ((size_t)n * 10 + 31) / 32;
        const size_t base = outW.size();
        outW.resize(base + outWords, 0);
        uint32* ow = &outW[base];
        entriesTotal += n;
        seen.assign(n, 0);

        startPairs(h, tris, starts, st);

        for (auto& pr : st) {
            uint32 p = pr.first;
            uint32 cnt = pr.second;
            if (cnt == 15) {
                for (;;) {
                    if ((uint64)p + 2 > n) {
                        c.fail("tricoll header %zu: extended bevel record at entry %u runs past the %u entries of the header", i, p, n);
                        break;
                    }
                    uint32 e0 = rd.get(p), e1 = rd.get(p + 1);
                    uint32 data = e0 | (e1 << 11);
                    uint32 rc = data & 0x7F;
                    uint32 ridx = data >> 7;
                    const uint32 ridxOut = ridx < oldToNew.size() ? oldToNew[ridx] : ridx;
                    extendedRuns++;
                    maxHeaderRef = std::max<uint64>(maxHeaderRef, ridxOut);
                    if (ridxOut >= kMaxExtendedHeader) {
                        if (!extOverflow) {
                            firstOverflowHeader = (uint32)i;
                            firstOverflowRef = ridx;
                        }
                        extOverflow++;
                        if (lastOverflowHeader != i) {
                            lastOverflowHeader = i;
                            extOverflowHeaders++;
                        }
                        break;
                    }
                    data = rc | (ridxOut << 7);
                    put10(ow, p, data & 0x3FF);
                    put10(ow, p + 1, data >> 10);
                    seen[p] = seen[p + 1] = 1;
                    p += 2;
                    if ((uint64)p + rc > n) {
                        c.fail("tricoll header %zu: extended bevel run of %u entries at entry %u runs past the %u entries of the header", i, rc, p, n);
                        break;
                    }
                    for (uint32 j = 0; j < rc; j++, p++) {
                        uint32 v = rd.get(p);
                        maxEntry = std::max<uint64>(maxEntry, v);
                        if (v > 1023) {
                            c.fail("tricoll header %zu: bevel entry %u has value %u, which does not fit R1's 10 bit entries (max 1023)", i, p, v);
                            continue;
                        }
                        put10(ow, p, v);
                        seen[p] = 1;
                    }
                    if (ridx == i || rc == 0) break;
                }
            } else {
                if ((uint64)p + cnt > n) {
                    c.fail("tricoll header %zu: bevel run of %u entries at entry %u runs past the %u entries of the header", i, cnt, p, n);
                    continue;
                }
                for (uint32 j = 0; j < cnt; j++, p++) {
                    uint32 v = rd.get(p);
                    maxEntry = std::max<uint64>(maxEntry, v);
                    if (v > 1023) {
                        c.fail("tricoll header %zu: bevel entry %u has value %u, which does not fit R1's 10 bit entries (max 1023)", i, p, v);
                        continue;
                    }
                    put10(ow, p, v);
                    seen[p] = 1;
                }
            }
        }
        for (uint32 k = 0; k < n; k++) entriesVisited += seen[k];
    }
    if (extOverflow)
        c.fail("%zu extended bevel records (in %zu of %zu headers) name a header index that does not fit R1's 13 bit field (max 8191) after reordering; first: header %u references index %u",
               extOverflow, extOverflowHeaders, hdr.size(), firstOverflowHeader, firstOverflowRef);
    c.throwIfFailed("tricoll (rule 3)");

    bool trianglesMoved = false;
    if (nMoved) {
        // Keep the triangles (0x42) and their bevel starts (0x60) in header order, as R2 and every stock file lay them out: header
        // i's triangles start where header i-1's end. (R1's loader copies by first_triangle and does not need it; the validators do.)
        std::vector<uint8> covered(tris.size(), 0);
        bool partition = true;
        for (const TricollHeader& h : outHdr) {
            if ((uint64)h.firstTriangle + h.numTriangles > tris.size()) { partition = false; break; }
            for (uint32 k = 0; k < h.numTriangles; k++)
                if (covered[h.firstTriangle + k]++) partition = false;
        }
        for (uint8 v : covered) partition = partition && v == 1;
        if (partition) {
            std::vector<uint32> newTris;
            std::vector<uint16> newStarts;
            newTris.reserve(tris.size());
            newStarts.reserve(starts.size());
            for (TricollHeader& h : outHdr) {
                const uint32 first = (uint32)newTris.size();
                newTris.insert(newTris.end(), tris.begin() + h.firstTriangle, tris.begin() + h.firstTriangle + h.numTriangles);
                newStarts.insert(newStarts.end(), starts.begin() + h.firstTriangle, starts.begin() + h.firstTriangle + h.numTriangles);
                h.firstTriangle = first;
            }
            c.lump[L_TRICOLL_TRIS] = pack(newTris);
            c.lump[L_BEVSTARTS] = pack(newStarts);
            trianglesMoved = true;
        }
    }
    c.lump[L_TRICOLL_HDR] = pack(outHdr);
    c.lump[L_BEVINDICES] = pack(outW);
    // lump 0x44 (nodes) keeps its format and order; 0x42 and 0x60 keep their format.
    c.say("[rule 3] tricoll: %zu headers (max %llu triangles each, limit 1024; max extended header ref %llu, limit 8191), %llu nodes (R1 formula needs %llu)",
          hdr.size(), (unsigned long long)maxTris, (unsigned long long)maxHeaderRef, (unsigned long long)nodeCount, (unsigned long long)nodesNeeded);
    if (nDowngraded)
        c.say("[rule 3] tricoll bevel chains cut: %zu headers needed an index below 8192 (own chain end or named by a chain), R1 has 8192; %zu headers (%zu chains, %zu rounds) keep only their own bevels (at most 14 per triangle): %zu bevels beyond 14 and %zu runs against other headers dropped, so those triangles can catch on the edges the dropped bevels covered",
              nNeedFirst, nDowngraded, nDowngradedChains, nDowngradeRounds, nDroppedOwn, nDroppedRuns);
    if (nMoved)
        c.say("[rule 3] tricoll header order: %zu headers are named by an extended bevel record (or end one on themselves), R1 names a header with 13 bits (index < 8192); %zu of them sat at index >= 8192 and swapped places with headers that need no low index (%zu primitive words in 0x59 renumbered, bevel records renumbered, triangles (0x42) and bevel starts (0x60) %s)",
              nNeedLow, nMoved, nPrimsRenumbered, trianglesMoved ? "moved with their headers" : "left in place: headers do not partition them");
    c.say("[rule 3] tricoll bevel stream: %zu words (11 bit) -> %zu words (10 bit); %llu entries, %llu reachable from triangle starts, max entry value %llu (limit 1023), %llu extended runs; unreachable entries are zeroed",
          inW.size(), outW.size(), (unsigned long long)entriesTotal, (unsigned long long)entriesVisited, (unsigned long long)maxEntry, (unsigned long long)extendedRuns);
    c.say("[rule 3] node lump (0x44), triangle lump (0x42), bevel starts (0x60): same record format in R1 and R2 (16, 4, 2 bytes), copied unchanged");
}

}  // namespace detail
}  // namespace bspdown
