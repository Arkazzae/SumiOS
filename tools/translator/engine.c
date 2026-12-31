/* Streaming inference for the two Marian base-memory models in prepare.py. */
#include "engine.h"
#include "layout.h"
#include <math.h>
#include <stddef.h>
#include <string.h>

enum {
    VOCAB = 32000,
    NORMAL = 263,
    PIECE = 24,
    PAGE = 512,
    PER_PAGE = 16,
    PAGES = VOCAB / PER_PAGE,
    INDEX_BYTES = (PAGES * PIECE + PAGE - 1) / PAGE * PAGE,
    SOURCE = 20,
    TARGETS = 50,
    LEVELS = 256 * 16,
    STEPS = 40,
    D = 384,
    FF = 1536,
    HEAD = 48,
    LAYERS = 4,
    CONTEXT = 6 * 6,
    DECODE = CONTEXT + 2 * LAYERS,
    MATRICES = DECODE + 6 * LAYERS,
    TILE = 12 * 1024
};

typedef struct {
    uint16_t length, id;
    float score;
    char text[PIECE];
} piece_t;

typedef struct {
    int8_t vector[D];
    float bias;
    char text[PIECE];
    uint16_t targets[TARGETS];
} word_t;

typedef struct {
    char magic[8];
    uint32_t decoder;
    float embedding, scale[MATRICES];
    uint8_t reserved[PAGE - 16 - 4 * MATRICES];
} header_t;

_Static_assert(PER_PAGE * sizeof(piece_t) == PAGE && sizeof(word_t) == PAGE &&
                   sizeof(header_t) == PAGE,
               "card record layout");
_Static_assert(VOCAB % PER_PAGE == 0 && TILE % PAGE == 0, "whole vocabulary pages");
_Static_assert(TILE % (2 * D) == 0 && TILE % FF == 0 && D * D % TILE == 0, "whole channel pairs");
_Static_assert(LEVELS <= FF * sizeof(float) && LEVELS <= (SOURCE - 2) * D * sizeof(float),
               "space for Q4 lookup in each phase");

/* The context for all four decoder layers has to survive between output pieces.
 * Store the top 16 bits of each float, with the full exponent. */
typedef struct {
    uint16_t key[D], value[D];
} context_t;

typedef struct {
    float score;
    uint16_t id;
} match_t;

typedef struct {
    union {
        struct {
            uint8_t shortlist[VOCAB / 8];
            match_t matches[MT_INPUT + 2][PIECE];
            uint8_t index[INDEX_BYTES], wanted[(PAGES + 7) / 8];
        } tokenizer;
        struct {
            context_t attention[SOURCE];
            float query[SOURCE * D];
        } encoder;
        float hidden[SOURCE * FF];
        context_t decoder[LAYERS * SOURCE];
    } work;
    float x[SOURCE * D], cell[LAYERS][D], temp[FF], bias[FF], frequency[D / 2];
    union {
        int8_t weights[TILE];
        float norm[2 * D];
        piece_t vocab[PER_PAGE];
        word_t word;
        uint8_t sector[PAGE];
    } io;
    header_t header;
    uint16_t candidates[SOURCE * (1 + TARGETS)], count;
    char input[MT_INPUT + 2];
    uint16_t ids[SOURCE], best_id;
    float best_score;
    unsigned length, cursor, matrix, column;
    uint32_t net_position;
    bool indexed, q4, sparse;
} model_t;

_Static_assert(sizeof(model_t) <= MT_BLOCK, "model exceeds app block");
_Static_assert((int)MT_BLOCK <= (int)OS_BLOCK_MAX, "block exceeds SDK limit");

static void stop(mt_job_t *job, mt_status_t status)
{
    if (job->net)
        os_close(job->net);
    if (job->lex)
        os_close(job->lex);
    if (job->vocab)
        os_close(job->vocab);
    job->net = job->lex = job->vocab = NULL;
    job->status = status;
}

void mt_cancel(mt_job_t *job)
{
    stop(job, MT_IDLE);
    job->result[0] = 0;
}

static bool take(mt_job_t *job, os_file_t *file, void *out, size_t n)
{
    if (os_read(file, out, n) != n)
        return false;
    job->bytes += n;
    return true;
}

static bool read_net(mt_job_t *job, model_t *m, void *out, size_t n)
{
    if (!take(job, job->net, out, n))
        return false;
    m->net_position += n;
    return true;
}

static bool seek_net(mt_job_t *job, model_t *m, uint32_t offset)
{
    m->net_position = offset;
    return os_seek(job->net, offset);
}

static bool word(mt_job_t *job, model_t *m, unsigned id)
{
    return os_seek(job->lex, (id + 1) * PAGE) && take(job, job->lex, &m->io.word, sizeof(word_t));
}

void mt_begin(mt_job_t *job, const char *input, bool from_english)
{
    mt_cancel(job);
    *job = (mt_job_t){0};
    model_t *m = os_memory(NULL);
    if (!m) {
        job->status = MT_READ_ERROR;
        return;
    }
    if (strlen(input) > MT_INPUT) {
        job->status = MT_TOO_LONG;
        return;
    }
    memset(m, 0, sizeof *m);
    /* SentencePiece's dummy prefix and whitespace marker are spaces on disk. */
    bool space = true;
    for (; *input; ++input) {
        if (*input == ' ') {
            space = true;
            continue;
        }
        if (space)
            m->input[m->length++] = ' ';
        space = false;
        m->input[m->length++] = *input;
    }
    if (!m->length)
        return;

    unsigned active = mt_active(from_english);
    if (active == MT_MANUAL) {
        job->net = os_open(from_english ? "/translator/enpl.net" : "/translator/plen.net", OS_READ);
        job->lex = os_open(from_english ? "/translator/enpl.lex" : "/translator/plen.lex", OS_READ);
        job->vocab = os_open("/translator/vocab.bin", OS_READ);
    } else {
        const char *q4 = from_english ? MT_DIR "/enpl-q4.net" : MT_DIR "/plen-q4.net";
        const char *i8 = from_english ? MT_DIR "/enpl-int8.net" : MT_DIR "/plen-int8.net";
        job->net = os_open(active == MT_Q4 ? q4 : i8, OS_READ);
        job->lex = os_open(from_english ? MT_DIR "/enpl.lex" : MT_DIR "/plen.lex", OS_READ);
        job->vocab = os_open(MT_DIR "/vocab.bin", OS_READ);
        job->bytes += 4;
    }
    if (!job->net || !job->lex || !job->vocab) {
        stop(job, MT_NO_MODEL);
        return;
    }
    if (!read_net(job, m, &m->header, sizeof m->header) ||
        memcmp(m->header.magic + 4, from_english ? "enpl" : "plen", 4) ||
        memcmp(m->header.magic, "NET", 3) || !take(job, job->lex, m->io.sector, PAGE) ||
        memcmp(m->io.sector, from_english ? "LEX1enpl" : "LEX1plen", 8) ||
        !take(job, job->vocab, m->io.sector, PAGE)) {
        stop(job, MT_READ_ERROR);
        return;
    }
    /* NET1 and NET4 have dense decoder FF2. NET2 and NET5 store its columns. */
    char version = m->header.magic[3];
    m->q4 = version == '4' || version == '5';
    m->sparse = version == '2' || version == '5';
    m->indexed = !memcmp(m->io.sector, "SPM2", 4);
    if ((active == MT_Q4 && version != '5') || (active == MT_INT8 && version != '2') ||
        (version != '1' && version != '2' && !m->q4) ||
        m->header.decoder != (m->q4 ? 6768128u : 11929088u) ||
        (!m->indexed && memcmp(m->io.sector, "SPM1", 4))) {
        stop(job, MT_READ_ERROR);
        return;
    }
    for (int i = 0; i < D / 2; ++i)
        m->frequency[i] = powf(0.0001f, (float)i / (D / 2 - 1));
    if (m->q4) {
        /* Reuse this decoder scratch space until all encoder rows are consumed. */
        uint8_t *levels = (uint8_t *)m->temp;
        for (int span = 0; span < 256; ++span)
            for (int n = 0; n < 16; ++n)
                levels[16 * span + n] = (n * span + 7) / 15;
    }
    job->status = MT_SPLITTING;
}

static void embed(model_t *m, float *x, const int8_t *vector, unsigned pos)
{
    float scale = sqrtf(D) * m->header.embedding;
    for (int i = 0; i < D / 2; i++) {
        float angle = pos * m->frequency[i];
        x[i] = sinf(angle) + (vector ? scale * vector[i] : 0);
        x[i + D / 2] = cosf(angle) + (vector ? scale * vector[i + D / 2] : 0);
    }
}

static void allow(model_t *m, unsigned id)
{
    /* Drop control and byte pieces but keep EOS. */
    if (!id || (id >= NORMAL && id < VOCAB))
        m->work.tokenizer.shortlist[id / 8] |= 1u << (id % 8);
}

static mt_status_t segment(mt_job_t *job, model_t *m)
{
    /* Unigram Viterbi. A zero id is an unreachable suffix except at the end. */
    match_t best[MT_INPUT + 2] = {0};
    uint8_t span[MT_INPUT + 2] = {0};
    for (int i = (int)m->length - 1; i >= 0; --i) {
        for (unsigned n = 1; n < PIECE && i + n <= m->length; ++n) {
            match_t part = m->work.tokenizer.matches[i][n];
            if (!part.id || (i + n != m->length && !best[i + n].id))
                continue;
            part.score += best[i + n].score;
            if (!best[i].id || part.score > best[i].score) {
                best[i] = part;
                span[i] = n;
            }
        }
    }
    if (!best[0].id)
        return MT_UNKNOWN;
    for (unsigned i = 0; i < m->length; i += span[i]) {
        if (job->source == SOURCE - 1)
            return MT_TOO_LONG;
        m->ids[job->source++] = best[i].id;
    }
    m->ids[job->source++] = 0;
    for (unsigned i = 0; i < job->source; i++) {
        if (!word(job, m, m->ids[i]))
            return MT_READ_ERROR;
        allow(m, m->ids[i]);
        for (int j = 0; j < TARGETS; j++)
            allow(m, m->io.word.targets[j]);
        embed(m, m->x + i * D, m->io.word.vector, i);
    }
    /* At most TARGETS entries and the source ID itself per source piece. */
    for (unsigned id = 0; id < VOCAB; ++id)
        if (m->work.tokenizer.shortlist[id / 8] & (1u << (id % 8)))
            m->candidates[m->count++] = id;
    return MT_ENCODING;
}

/* Each possible substring belongs to the last page whose first key is <= it.
 * Mark pages before reading any of them, so the FAT walk only moves forward. */
static void mark_pages(model_t *m)
{
    for (unsigned i = 0; i < m->length; ++i) {
        char key[PIECE] = {0};
        unsigned lo = 0;
        for (unsigned n = 0; n < PIECE - 1 && i + n < m->length; ++n) {
            key[n] = m->input[i + n];
            unsigned hi = PAGES;
            while (hi - lo > 1) {
                unsigned mid = (lo + hi) / 2;
                if (memcmp(m->work.tokenizer.index + mid * PIECE, key, PIECE) <= 0)
                    lo = mid;
                else
                    hi = mid;
            }
            m->work.tokenizer.wanted[lo / 8] |= 1u << (lo % 8);
        }
    }
}

static mt_status_t split(mt_job_t *job, model_t *m)
{
    if (m->indexed && m->cursor < INDEX_BYTES) {
        unsigned n = INDEX_BYTES - m->cursor;
        if (n > TILE)
            n = TILE;
        if (!take(job, job->vocab, m->work.tokenizer.index + m->cursor, n))
            return MT_READ_ERROR;
        m->cursor += n;
        if (m->cursor == INDEX_BYTES)
            mark_pages(m);
        return MT_SPLITTING;
    }
    unsigned base = m->indexed ? INDEX_BYTES : 0;
    unsigned page = (m->cursor - base) / PAGE;
    unsigned reads = 0;
    while (page < PAGES && reads < TILE / PAGE) {
        unsigned start = page++;
        if (m->indexed) {
            if (!(m->work.tokenizer.wanted[start / 8] & (1u << (start % 8))))
                continue;
            if (!os_seek(job->vocab, PAGE + base + start * PAGE))
                return MT_READ_ERROR;
        }
        if (!take(job, job->vocab, m->io.vocab, PAGE))
            return MT_READ_ERROR;
        ++reads;
        for (unsigned r = 0; r < PER_PAGE; ++r) {
            const piece_t *p = &m->io.vocab[r];
            unsigned id = m->indexed ? p->id : start * PER_PAGE + r;
            if (id < NORMAL)
                continue;
            unsigned n = p->length;
            if (id >= VOCAB || !n || n >= PIECE)
                return MT_READ_ERROR;
            for (unsigned i = 0; i + n <= m->length; i++)
                if (m->input[i] == p->text[0] && !memcmp(m->input + i, p->text, n))
                    m->work.tokenizer.matches[i][n] = (match_t){p->score, id};
        }
    }
    m->cursor = base + page * PAGE;
    if (page < PAGES)
        return MT_SPLITTING;
    os_close(job->vocab);
    job->vocab = NULL;
    return segment(job, m);
}

static uint16_t compact(float x)
{
    uint32_t bits;
    memcpy(&bits, &x, sizeof bits);
    return (uint16_t)((bits + 0x8000u) >> 16);
}

static float expand(uint16_t x)
{
    uint32_t bits = (uint32_t)x << 16;
    float value;
    memcpy(&value, &bits, sizeof value);
    return value;
}

static void attend(const context_t *ctx, float *query, unsigned rows)
{
    float scores[SOURCE];
    for (int h = 0; h < D; h += HEAD) {
        float maximum = -INFINITY;
        for (unsigned r = 0; r < rows; ++r) {
            float s = 0;
            const uint16_t *key = ctx[r].key + h;
            for (int i = 0; i < HEAD; i++)
                s += query[h + i] * expand(key[i]);
            scores[r] = s * (1.0f / sqrtf(HEAD));
            if (scores[r] > maximum)
                maximum = scores[r];
        }
        float sum = 0;
        for (unsigned r = 0; r < rows; ++r) {
            scores[r] = expf(scores[r] - maximum);
            sum += scores[r];
        }
        for (int i = 0; i < HEAD; i++) {
            float s = 0;
            for (unsigned r = 0; r < rows; r++)
                s += scores[r] * expand(ctx[r].value[h + i]);
            query[h + i] = s / sum;
        }
    }
}

static void normalize(float *x, const float *norm)
{
    float mean = 0, variance = 0;
    for (int i = 0; i < D; i++)
        mean += x[i];
    mean /= D;
    for (int i = 0; i < D; i++) {
        float d = x[i] - mean;
        variance += d * d;
    }
    float gain = 1.0f / sqrtf(variance / D + 1e-6f);
    for (int i = 0; i < D; i++)
        x[i] = (x[i] - mean) * gain * norm[i] + norm[i + D];
}

static float dot(const float *x, const int8_t *w, unsigned width)
{
    float sum = 0;
    for (unsigned i = 0; i < width; ++i)
        sum += x[i] * w[i];
    return sum;
}

/* Accumulate two output channels for four positions at once. This shares
 * weight conversions and input loads without reordering a single dot product. */
static void products(float sums[2][SOURCE], const float *x, const int8_t *w, unsigned rows)
{
    unsigned r = 0;
    for (; r + 4 <= rows; r += 4, x += 4 * D) {
        float a = 0, b = 0, c = 0, d = 0;
        float e = 0, f = 0, g = 0, h = 0;
        for (int i = 0; i < D; ++i) {
            float u = w[i], v = w[D + i];
            a += x[i] * u;
            b += x[D + i] * u;
            c += x[2 * D + i] * u;
            d += x[3 * D + i] * u;
            e += x[i] * v;
            f += x[D + i] * v;
            g += x[2 * D + i] * v;
            h += x[3 * D + i] * v;
        }
        sums[0][r] = a;
        sums[0][r + 1] = b;
        sums[0][r + 2] = c;
        sums[0][r + 3] = d;
        sums[1][r] = e;
        sums[1][r + 1] = f;
        sums[1][r + 2] = g;
        sums[1][r + 3] = h;
    }
    for (; r < rows; ++r, x += D) {
        float a = 0, b = 0;
        for (int i = 0; i < D; ++i) {
            a += x[i] * w[i];
            b += x[i] * w[D + i];
        }
        sums[0][r] = a;
        sums[1][r] = b;
    }
}

/* Dense FF2 tiles contain eight output rows. Test each ReLU value once for
 * all eight, including when reading older models with dense decoder FF2. */
static void outer_tile(model_t *m, const float *hidden, unsigned rows)
{
    enum { N = TILE / FF };
    const int8_t *w = m->io.weights;
    for (unsigned r = 0; r < rows; ++r) {
        float sum[N] = {0};
        for (int i = 0; i < FF; ++i) {
            float x = hidden[r * FF + i];
            if (x != 0)
                for (int j = 0; j < N; ++j)
                    sum[j] += x * w[j * FF + i];
        }
        for (int j = 0; j < N; ++j) {
            unsigned c = m->column + j;
            m->x[r * D + c] += sum[j] * m->header.scale[m->matrix] + m->bias[c];
        }
    }
}

static bool weights(mt_job_t *job, model_t *m)
{
    int8_t *out = m->io.weights;
    if (!m->q4)
        return read_net(job, m, out, TILE);
    /* Expand towards the end of the buffer. Even in the last group the
     * packed byte is loaded before either output can overwrite it. */
    enum { PACKED = TILE / 32 * 18 };
    const uint8_t *p = (uint8_t *)out + TILE - PACKED;
    if (!read_net(job, m, out + TILE - PACKED, PACKED))
        return false;
    const uint8_t *levels = (const uint8_t *)(m->matrix < DECODE ? m->temp : m->x + 2 * D);
    for (int group = 0; group < TILE / 32; ++group) {
        int low = (int8_t)*p++;
        const uint8_t *values = levels + 16 * *p++;
        for (int j = 0; j < 16; ++j) {
            int pair = *p++;
            *out++ = low + values[pair & 15];
            *out++ = low + values[pair >> 4];
        }
    }
    return true;
}

/* Order within an encoder layer: K V Q O FF1 FF2. Precompute all decoder K,V
 * projections from the encoded sentence. Each decoder step can then reuse them
 * and only needs the recurrent pair W,F followed by Q O FF1 FF2 per layer. */
enum { KEY, VALUE, QUERY, OUTPUT, INNER, OUTER, RECURRENT, GATE };

/* One FF2 input contributes a column of 384 weights. Skip zero inputs in
 * runs, including any gap before the norm. Preserve dense accumulation order.
 * During decoding only x[0..D) is live, so the next row can hold the sums. */
static bool sparse_outer(mt_job_t *job, model_t *m)
{
    float *sum = m->x + D;
    if (!m->column)
        memset(sum, 0, D * sizeof(float));
    unsigned reads = 0;
    while (m->column < FF && reads < TILE / PAGE) {
        unsigned start = m->column;
        while (m->column < FF && !m->temp[m->column])
            ++m->column;
        if (m->column != start) {
            if (!seek_net(job, m, m->net_position + (m->column - start) * PAGE))
                return false;
            if (m->column == FF)
                break;
        }
        if (!read_net(job, m, m->io.weights, PAGE))
            return false;
        float x = m->temp[m->column++];
        for (int c = 0; c < D; ++c)
            sum[c] += x * m->io.weights[c];
        ++reads;
    }
    if (m->column == FF)
        for (int c = 0; c < D; ++c)
            m->x[c] += sum[c] * m->header.scale[m->matrix] + m->bias[c];
    return true;
}

static void dense_tile(model_t *m, context_t *ctx, unsigned op, unsigned layer, unsigned rows)
{
    unsigned at = m->matrix;
    float *q = at >= DECODE ? m->temp : m->work.encoder.query;
    float *hidden = at >= DECODE ? m->temp : m->work.hidden;
    const float *input = op == OUTPUT ? q : m->x;
    unsigned end = m->column + TILE / D;
    for (unsigned first = m->column; first < end; first += 2) {
        const int8_t *w = m->io.weights + (first - m->column) * D;
        float sums[2][SOURCE];
        products(sums, input, w, rows);
        for (unsigned k = 0; k < 2; ++k) {
            unsigned c = first + k;
            for (unsigned r = 0; r < rows; ++r) {
                float y = sums[k][r] * m->header.scale[at] + m->bias[c];
                unsigned j = r * D + c;
                switch (op) {
                case KEY:
                    ctx[r].key[c] = compact(y);
                    break;
                case VALUE:
                    ctx[r].value[c] = compact(y);
                    break;
                case RECURRENT:
                    m->temp[c] = y;
                    break;
                case GATE: {
                    /* SSRU keeps the cell before ReLU across output pieces. */
                    float gate = 1.0f / (1.0f + expf(-y));
                    float state = gate * m->cell[layer][c] + (1 - gate) * m->temp[c];
                    m->cell[layer][c] = state;
                    m->temp[c] = state > 0 ? state : 0;
                    break;
                }
                case QUERY:
                    q[j] = y;
                    break;
                case INNER:
                    hidden[r * FF + c] = y > 0 ? y : 0;
                    break;
                case OUTPUT:
                    m->x[j] += y;
                    break;
                }
            }
        }
    }
    m->column = end;
}

static bool project(mt_job_t *job, model_t *m)
{
    unsigned at = m->matrix;
    bool encoder = at < CONTEXT, decoding = at >= DECODE;
    unsigned op = encoder ? at % 6 : decoding ? (at - DECODE) % 6 : (at - CONTEXT) % 2;
    if (decoding && op < 2)
        op = op == 0 ? RECURRENT : GATE;
    unsigned layer = encoder ? 0 : decoding ? (at - DECODE) / 6 : (at - CONTEXT) / 2;
    context_t *ctx = encoder ? m->work.encoder.attention : m->work.decoder + layer * job->source;
    float *q = decoding ? m->temp : m->work.encoder.query;
    unsigned rows = decoding ? 1 : job->source;
    unsigned columns = op == INNER ? FF : D;
    bool sparse = decoding && op == OUTER && m->sparse;
    if (!m->column && !read_net(job, m, m->bias, columns * sizeof(float)))
        return false;
    if (sparse) {
        if (!sparse_outer(job, m))
            return false;
    } else {
        if (!weights(job, m))
            return false;
        if (op == OUTER) {
            outer_tile(m, decoding ? m->temp : m->work.hidden, rows);
            m->column += TILE / FF;
        } else {
            dense_tile(m, ctx, op, layer, rows);
        }
    }
    if (m->column < (sparse ? FF : columns))
        return true;
    if (op == QUERY)
        for (unsigned r = 0; r < rows; r++)
            attend(ctx, q + r * D, job->source);
    if (op == GATE)
        for (int c = 0; c < D; ++c)
            m->x[c] += m->temp[c];
    if (op == GATE || op == OUTPUT || op == OUTER) {
        if (!read_net(job, m, m->io.norm, sizeof m->io.norm))
            return false;
        for (unsigned r = 0; r < rows; ++r)
            normalize(m->x + r * D, m->io.norm);
    }
    m->column = 0;
    m->matrix++;
    if (m->matrix == DECODE) {
        /* The decoder uses x[0..D) for the residual and x[D..2*D) for FF2. */
        if (m->q4)
            memcpy(m->x + 2 * D, m->temp, LEVELS);
        embed(m, m->x, NULL, 0);
        job->status = MT_DECODING;
    } else if (m->matrix == MATRICES) {
        m->cursor = 0;
        m->best_score = -INFINITY;
    }
    return true;
}

/* Keep the last candidates (the longest FAT walks) in unused context rows
 * and the unused tail of x. Only the embedding and bias are needed for scoring.
 * Both spans are accessed as bytes so cached records need no alignment. */
static bool candidate(mt_job_t *job, model_t *m, unsigned rank)
{
    enum { SIZE = offsetof(word_t, text), START = 2 * D * sizeof(float) + LEVELS };
    unsigned slot = m->count - 1 - rank;
    unsigned used = LAYERS * job->source * sizeof(context_t);
    unsigned slots = (sizeof m->work.decoder - used) / SIZE;
    uint8_t *cache = NULL;
    if (slot < slots)
        cache = (uint8_t *)&m->work.decoder + used + slot * SIZE;
    else if (slot - slots < (sizeof m->x - START) / SIZE)
        cache = (uint8_t *)&m->x + START + (slot - slots) * SIZE;

    if (cache && job->generated) {
        memcpy(&m->io.word, cache, SIZE);
        return true;
    }
    if (!word(job, m, m->candidates[rank]))
        return false;
    if (cache)
        memcpy(cache, &m->io.word, SIZE);
    return true;
}

static mt_status_t select_piece(mt_job_t *job, model_t *m)
{
    unsigned end = m->cursor + TILE / PAGE;
    for (; m->cursor < m->count; ++m->cursor) {
        if (m->cursor == end)
            return MT_DECODING;
        if (!candidate(job, m, m->cursor))
            return MT_READ_ERROR;
        float score = dot(m->x, m->io.word.vector, D) * m->header.embedding + m->io.word.bias;
        if (score > m->best_score) {
            m->best_id = m->candidates[m->cursor];
            m->best_score = score;
        }
    }
    if (!isfinite(m->best_score))
        return MT_READ_ERROR;
    if (!m->best_id)
        return job->generated ? MT_DONE : MT_NO_RESULT;
    if (!word(job, m, m->best_id))
        return MT_READ_ERROR;
    const char *part = m->io.word.text;
    if (part[PIECE - 1] || !part[0])
        return MT_READ_ERROR;
    if (!job->generated && part[0] == ' ')
        ++part;
    size_t n = strlen(job->result), len = strlen(part);
    if (len + n >= sizeof job->result)
        return MT_LIMIT;
    memcpy(job->result + n, part, len + 1);
    if (++job->generated == STEPS)
        return MT_LIMIT;
    if (!seek_net(job, m, m->header.decoder))
        return MT_READ_ERROR;
    embed(m, m->x, m->io.word.vector, job->generated);
    m->matrix = DECODE;
    return MT_DECODING;
}

void mt_step(mt_job_t *job)
{
    model_t *m = os_memory(NULL);
    if (!mt_running(job))
        return;
    if (job->status == MT_SPLITTING)
        job->status = split(job, m);
    else if (m->matrix == MATRICES)
        job->status = select_piece(job, m);
    else if (!project(job, m))
        job->status = MT_READ_ERROR;
    if (!mt_running(job))
        stop(job, job->status);
}
