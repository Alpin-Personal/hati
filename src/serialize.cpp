#include "serialize.h"

#include <cstdint>
#include <string>
#include <vector>

#include "charset.h"
#include "common.h"
#include "program.h"

/* Wire format (all multi-byte quantities are LEB128 varints):
 *
 *   magic      4 bytes  "HATI"
 *   version    1 byte   kVersion
 *   <program>
 *
 * where <program> is, in order:
 *
 *   flags            varint
 *   start            varint
 *   num_captures     varint
 *   anchored_begin   varint (0/1)
 *   prefix_class     zigzag varint (may be -1)
 *   needs_backtrack  varint (0/1)
 *   needs_captures   varint (0/1)
 *   code count       varint, then per Inst:
 *       op           1 byte
 *       x            zigzag varint
 *       y            zigzag varint
 *       cp         varint
 *   class count      varint, then per CharSet:
 *       range count  varint, then per Range: lo varint, hi varint
 *   group count      varint, then per name: length varint, raw bytes
 *   required_prefix  length varint, raw bytes
 *   look count       varint, then each look sub-program written recursively as
 *                    another <program> block (no magic/version of its own)
 *
 * The magic/version pair appears exactly once, at the very front; nested
 * look-around programs reuse the same <program> layout without repeating it. */

namespace hati {

namespace {

const char kMagic[4] = {'H', 'A', 'T', 'I'};
const uint8_t kVersion = 1;

/* ------------------------------------------------------------------------- *
 * Writing
 * ------------------------------------------------------------------------- */

/* Append an unsigned value in LEB128: seven bits per byte, little end first,
 * high bit set on every byte but the last. */
void put_uvarint(std::string *out, uint64_t v) {
    while (v >= 0x80) {
        out->push_back(static_cast<char>((v & 0x7f) | 0x80));
        v >>= 7;
    }
    out->push_back(static_cast<char>(v));
}

/* Map a signed value onto an unsigned one so that small magnitudes of either
 * sign stay small (zigzag), then emit it as a uvarint. */
void put_svarint(std::string *out, int64_t v) {
    uint64_t zz = (static_cast<uint64_t>(v) << 1) ^ static_cast<uint64_t>(v >> 63);
    put_uvarint(out, zz);
}

/* Length-prefixed raw bytes. */
void put_bytes(std::string *out, const std::string &s) {
    put_uvarint(out, s.size());
    out->append(s);
}

/* Serialize one Program body (no magic/version) into `out`.  Recurses through
 * the look-around table. */
void write_program(std::string *out, const Program &prog) {
    put_uvarint(out, prog.flags);
    put_svarint(out, prog.start);
    put_svarint(out, prog.num_captures);
    put_uvarint(out, prog.anchored_begin ? 1 : 0);
    put_svarint(out, prog.prefix_class);
    put_uvarint(out, prog.needs_backtrack ? 1 : 0);
    put_uvarint(out, prog.needs_captures ? 1 : 0);

    put_uvarint(out, prog.code.size());
    for (const Inst &in : prog.code) {
        out->push_back(static_cast<char>(static_cast<uint8_t>(in.op)));
        put_svarint(out, in.x);
        put_svarint(out, in.y);
        put_uvarint(out, in.cp);
    }

    put_uvarint(out, prog.classes.size());
    for (const CharSet &cs : prog.classes) {
        const std::vector<Range> &rs = cs.ranges();
        put_uvarint(out, rs.size());
        for (const Range &r : rs) {
            put_uvarint(out, r.lo);
            put_uvarint(out, r.hi);
        }
    }

    put_uvarint(out, prog.group_names.size());
    for (const std::string &name : prog.group_names) {
        put_bytes(out, name);
    }

    put_bytes(out, prog.required_prefix);

    put_uvarint(out, prog.looks.size());
    for (const std::shared_ptr<Program> &look : prog.looks) {
        /* A null slot is encoded as an empty program body so indices line up
         * on the way back in. */
        if (look) {
            write_program(out, *look);
        } else {
            write_program(out, Program());
        }
    }
}

/* ------------------------------------------------------------------------- *
 * Reading
 * ------------------------------------------------------------------------- */

/* A cursor over the input that refuses to read past the end.  Every accessor
 * returns false the moment a read would exceed `size`, and once a reader has
 * failed the caller abandons the whole decode. */
struct Reader {
    const uint8_t *data;
    size_t size;
    size_t pos;

    Reader(Span s)
        : data(reinterpret_cast<const uint8_t *>(s.data)), size(s.size), pos(0) {}

    /* Bytes still unread. */
    size_t remaining() const { return size - pos; }

    /* Read a single raw byte. */
    bool get_u8(uint8_t *out) {
        if (pos >= size) return false;
        *out = data[pos++];
        return true;
    }

    /* Match a fixed byte sequence (used for the magic tag). */
    bool expect(const char *lit, size_t n) {
        if (remaining() < n) return false;
        for (size_t i = 0; i < n; ++i) {
            if (data[pos + i] != static_cast<uint8_t>(lit[i])) return false;
        }
        pos += n;
        return true;
    }

    /* Decode a LEB128 unsigned varint.  Rejects a run that never terminates
     * within the buffer, and caps the shift so a malformed 10th continuation
     * byte cannot cause undefined shifts. */
    bool get_uvarint(uint64_t *out) {
        uint64_t result = 0;
        int shift = 0;
        while (true) {
            if (pos >= size) return false;       /* ran off the end mid-varint */
            uint8_t byte = data[pos++];
            if (shift < 64) {
                result |= (static_cast<uint64_t>(byte & 0x7f) << shift);
            } else if ((byte & 0x7f) != 0) {
                return false;                     /* overlong / out of range    */
            }
            if ((byte & 0x80) == 0) break;
            shift += 7;
            if (shift > 63) {
                /* One more byte is allowed only if it carries no payload and
                 * clears the continuation bit; anything else overflows. */
                if (shift >= 70) return false;
            }
        }
        *out = result;
        return true;
    }

    /* Decode a zigzag-encoded signed varint. */
    bool get_svarint(int64_t *out) {
        uint64_t zz;
        if (!get_uvarint(&zz)) return false;
        *out = static_cast<int64_t>((zz >> 1) ^ (~(zz & 1) + 1));
        return true;
    }

    /* Read a length-prefixed byte string. */
    bool get_bytes(std::string *out) {
        uint64_t len;
        if (!get_uvarint(&len)) return false;
        if (len > remaining()) return false;      /* claimed length is a lie    */
        out->assign(reinterpret_cast<const char *>(data + pos), len);
        pos += len;
        return true;
    }
};

/* A varint that names a small non-negative count is read here so the (very
 * common) count-then-loop pattern stays terse.  We reject counts that could
 * not possibly fit even one byte each in what remains, which turns an absurd
 * length into an early failure instead of a doomed reserve. */
bool get_count(Reader *r, uint64_t *out) {
    if (!r->get_uvarint(out)) return false;
    if (*out > r->remaining()) return false;
    return true;
}

bool read_int(Reader *r, int *out) {
    int64_t v;
    if (!r->get_svarint(&v)) return false;
    *out = static_cast<int>(v);
    return true;
}

/* Decode one Program body (no magic/version) at the cursor.  Mirrors
 * write_program and recurses for look-arounds. */
bool read_program(Reader *r, Program *prog) {
    uint64_t flags;
    if (!r->get_uvarint(&flags)) return false;
    prog->flags = static_cast<unsigned>(flags);

    if (!read_int(r, &prog->start)) return false;
    if (!read_int(r, &prog->num_captures)) return false;

    uint64_t b;
    if (!r->get_uvarint(&b)) return false;
    prog->anchored_begin = (b != 0);

    if (!read_int(r, &prog->prefix_class)) return false;

    if (!r->get_uvarint(&b)) return false;
    prog->needs_backtrack = (b != 0);
    if (!r->get_uvarint(&b)) return false;
    prog->needs_captures = (b != 0);

    /* Instructions. */
    uint64_t code_n;
    if (!get_count(r, &code_n)) return false;
    prog->code.clear();
    prog->code.reserve(static_cast<size_t>(code_n));
    for (uint64_t i = 0; i < code_n; ++i) {
        uint8_t op_byte;
        if (!r->get_u8(&op_byte)) return false;
        if (op_byte > static_cast<uint8_t>(Op::Nop)) return false;  /* unknown op */

        Inst in;
        in.op = static_cast<Op>(op_byte);

        int64_t x, y;
        uint64_t cp;
        if (!r->get_svarint(&x)) return false;
        if (!r->get_svarint(&y)) return false;
        if (!r->get_uvarint(&cp)) return false;
        in.x = static_cast<int32_t>(x);
        in.y = static_cast<int32_t>(y);
        in.cp = static_cast<uint32_t>(cp);
        prog->code.push_back(in);
    }

    /* Character classes. */
    uint64_t class_n;
    if (!get_count(r, &class_n)) return false;
    prog->classes.clear();
    prog->classes.reserve(static_cast<size_t>(class_n));
    for (uint64_t i = 0; i < class_n; ++i) {
        uint64_t range_n;
        if (!get_count(r, &range_n)) return false;
        CharSet cs;
        for (uint64_t j = 0; j < range_n; ++j) {
            uint64_t lo, hi;
            if (!r->get_uvarint(&lo)) return false;
            if (!r->get_uvarint(&hi)) return false;
            cs.add_range(static_cast<uint32_t>(lo), static_cast<uint32_t>(hi));
        }
        /* Re-fold: add_range leaves the set marked dirty, and every consumer
         * expects a normalized class. */
        cs.normalize();
        prog->classes.push_back(std::move(cs));
    }

    /* Group names. */
    uint64_t group_n;
    if (!get_count(r, &group_n)) return false;
    prog->group_names.clear();
    prog->group_names.reserve(static_cast<size_t>(group_n));
    for (uint64_t i = 0; i < group_n; ++i) {
        std::string name;
        if (!r->get_bytes(&name)) return false;
        prog->group_names.push_back(std::move(name));
    }

    /* Required literal prefix. */
    if (!r->get_bytes(&prog->required_prefix)) return false;

    /* Look-around sub-programs, decoded recursively. */
    uint64_t look_n;
    if (!get_count(r, &look_n)) return false;
    prog->looks.clear();
    prog->looks.reserve(static_cast<size_t>(look_n));
    for (uint64_t i = 0; i < look_n; ++i) {
        std::shared_ptr<Program> sub = std::make_shared<Program>();
        if (!read_program(r, sub.get())) return false;
        prog->looks.push_back(std::move(sub));
    }

    return true;
}

}  // namespace

std::string serialize_program(const Program &prog) {
    std::string out;
    out.append(kMagic, sizeof(kMagic));
    out.push_back(static_cast<char>(kVersion));
    write_program(&out, prog);
    return out;
}

bool deserialize_program(Span bytes, Program *out) {
    if (out == nullptr) return false;

    Reader r(bytes);
    if (!r.expect(kMagic, sizeof(kMagic))) return false;

    uint8_t version;
    if (!r.get_u8(&version)) return false;
    if (version != kVersion) return false;

    Program tmp;
    if (!read_program(&r, &tmp)) return false;

    /* A well-formed blob is consumed exactly; trailing garbage is treated as
     * corruption rather than silently ignored. */
    if (r.remaining() != 0) return false;

    *out = std::move(tmp);
    return true;
}

}  // namespace hati
