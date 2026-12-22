#include "rx.h"

#include <stdlib.h>
#include <string.h>

/* ---- syntax tree ---- */

enum { NODE_EMPTY, NODE_CHAR, NODE_CLASS, NODE_CAT, NODE_ALT, NODE_REPEAT };
enum { UNBOUNDED = -1, MAX_REPEAT = 64, MAX_PROGRAM = 0xFFFF };

typedef struct {
    int kind;
    mute_char c;            /* NODE_CHAR */
    int first, count;       /* NODE_CLASS: ranges; NODE_CAT, NODE_ALT: children */
    int minimum, maximum;   /* NODE_REPEAT */
    int child;              /* NODE_REPEAT */
} node;

typedef struct {
    const mute_char *pattern;
    size_t length, position;
    node *nodes;
    int node_count, node_capacity;
    int *children;          /* child lists of CAT and ALT nodes */
    int child_count, child_capacity;
    mute_char *ranges;      /* pairs: low, high */
    int range_count, range_capacity;
    bool failed;
} parser;

static int new_node(parser *p, int kind)
{
    if (p->node_count == p->node_capacity) {
        p->node_capacity = p->node_capacity ? p->node_capacity * 2 : 64;
        p->nodes = mute_realloc(p->nodes, (size_t)p->node_capacity * sizeof(node));
    }
    node *created = &p->nodes[p->node_count];
    memset(created, 0, sizeof(*created));
    created->kind = kind;
    return p->node_count++;
}

static int new_list(parser *p, int kind, const int *items, int count)
{
    int index = new_node(p, kind);
    if (p->child_count + count > p->child_capacity) {
        p->child_capacity = (p->child_count + count) * 2;
        p->children = mute_realloc(p->children, (size_t)p->child_capacity * sizeof(int));
    }
    memcpy(p->children + p->child_count, items, (size_t)count * sizeof(int));
    p->nodes[index].first = p->child_count;
    p->nodes[index].count = count;
    p->child_count += count;
    return index;
}

static void add_range(parser *p, mute_char low, mute_char high)
{
    if (p->range_count == p->range_capacity) {
        p->range_capacity = p->range_capacity ? p->range_capacity * 2 : 32;
        p->ranges = mute_realloc(p->ranges, (size_t)p->range_capacity * 2 * sizeof(mute_char));
    }
    p->ranges[p->range_count * 2] = low;
    p->ranges[p->range_count * 2 + 1] = high;
    p->range_count++;
}

static bool more(const parser *p) { return p->position < p->length; }
static mute_char peek(const parser *p) { return p->pattern[p->position]; }

static int parse_alternation(parser *p, int depth);

static int parse_class(parser *p)
{
    int index = new_node(p, NODE_CLASS);
    int first = p->range_count;
    bool closed = false;
    while (more(p)) {
        mute_char low = p->pattern[p->position++];
        if (low == ']' && p->range_count > first) {
            closed = true;
            break;
        }
        if (low == '\\' && more(p))
            low = p->pattern[p->position++];
        mute_char high = low;
        if (p->position + 1 < p->length && peek(p) == '-' && p->pattern[p->position + 1] != ']') {
            p->position++;
            high = p->pattern[p->position++];
            if (high == '\\' && more(p))
                high = p->pattern[p->position++];
            if (high < low)
                p->failed = true;
        }
        add_range(p, low, high);
    }
    if (!closed)
        p->failed = true;
    p->nodes[index].first = first;
    p->nodes[index].count = p->range_count - first;
    return index;
}

static int parse_number(parser *p)
{
    int value = 0, digits = 0;
    while (more(p) && peek(p) >= '0' && peek(p) <= '9' && value <= MAX_REPEAT) {
        value = value * 10 + (int)(p->pattern[p->position++] - '0');
        digits++;
    }
    if (!digits || value > MAX_REPEAT)
        p->failed = true;
    return value;
}

static int parse_atom(parser *p, int depth)
{
    mute_char c = p->pattern[p->position++];
    if (c == '(') {
        if (p->position + 1 < p->length && peek(p) == '?' && p->pattern[p->position + 1] == ':')
            p->position += 2;
        int inner = parse_alternation(p, depth + 1);
        if (!more(p) || p->pattern[p->position++] != ')')
            p->failed = true;
        return inner;
    }
    if (c == '[')
        return parse_class(p);
    if (c == '\\') {
        if (!more(p)) {
            p->failed = true;
            return new_node(p, NODE_EMPTY);
        }
        c = p->pattern[p->position++];
        if (c == 'Z') {
            /* The whole text is matched anyway; only legal as the last thing. */
            if (more(p) || depth)
                p->failed = true;
            return new_node(p, NODE_EMPTY);
        }
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))
            p->failed = true;   /* classes and backreferences are not supported */
    } else if (c == '*' || c == '+' || c == '?' || c == '{' || c == '}' || c == ']' || c == '^' || c == '$'
               || c == '.') {
        p->failed = true;
    }
    int index = new_node(p, NODE_CHAR);
    p->nodes[index].c = c;
    return index;
}

static int parse_repeat(parser *p, int depth)
{
    int atom = parse_atom(p, depth);
    while (more(p) && !p->failed) {
        mute_char c = peek(p);
        int minimum, maximum;
        if (c == '?') {
            minimum = 0; maximum = 1; p->position++;
        } else if (c == '*') {
            minimum = 0; maximum = UNBOUNDED; p->position++;
        } else if (c == '+') {
            minimum = 1; maximum = UNBOUNDED; p->position++;
        } else if (c == '{') {
            p->position++;
            minimum = maximum = parse_number(p);
            if (more(p) && peek(p) == ',') {
                p->position++;
                maximum = (more(p) && peek(p) == '}') ? UNBOUNDED : parse_number(p);
            }
            if (!more(p) || p->pattern[p->position++] != '}' || (maximum != UNBOUNDED && maximum < minimum))
                p->failed = true;
        } else {
            break;
        }
        int repeat = new_node(p, NODE_REPEAT);
        p->nodes[repeat].minimum = minimum;
        p->nodes[repeat].maximum = maximum;
        p->nodes[repeat].child = atom;
        atom = repeat;
    }
    return atom;
}

static int parse_concatenation(parser *p, int depth)
{
    int items[256], count = 0;
    while (more(p) && peek(p) != '|' && peek(p) != ')' && !p->failed) {
        if (count == 256) {
            p->failed = true;
            break;
        }
        items[count++] = parse_repeat(p, depth);
    }
    if (count == 1)
        return items[0];
    return count ? new_list(p, NODE_CAT, items, count) : new_node(p, NODE_EMPTY);
}

static int parse_alternation(parser *p, int depth)
{
    int items[256], count = 0;
    if (depth > 32) {
        p->failed = true;
        return new_node(p, NODE_EMPTY);
    }
    items[count++] = parse_concatenation(p, depth);
    while (more(p) && peek(p) == '|' && !p->failed) {
        p->position++;
        if (count == 256) {
            p->failed = true;
            break;
        }
        items[count++] = parse_concatenation(p, depth);
    }
    return count == 1 ? items[0] : new_list(p, NODE_ALT, items, count);
}

/* ---- program ---- */

enum { OP_CHAR, OP_CLASS, OP_SPLIT, OP_JUMP, OP_MATCH };

typedef struct {
    uint32_t op;
    uint32_t a;   /* CHAR: code point; CLASS: first range; SPLIT, JUMP: target */
    uint32_t b;   /* CLASS: range count; SPLIT: second target */
} instruction;

struct mute_rx {
    instruction *program;
    size_t count, capacity;
    mute_char *ranges;
    /* Scratch for one match: a generation stamp per instruction and two thread lists. */
    uint32_t *seen, generation;
    uint16_t *current, *next, *stack;
    /* The threads that are waiting before any text is read. */
    uint16_t *start;
    size_t start_count;
    bool start_matches;
    bool failed;
};

static size_t emit(mute_rx *rx, uint32_t op, uint32_t a, uint32_t b)
{
    if (rx->count == rx->capacity) {
        rx->capacity = rx->capacity ? rx->capacity * 2 : 128;
        rx->program = mute_realloc(rx->program, rx->capacity * sizeof(instruction));
    }
    if (rx->count >= MAX_PROGRAM)
        rx->failed = true;
    rx->program[rx->count] = (instruction){op, a, b};
    return rx->count++;
}

static void generate(mute_rx *rx, const parser *p, int index)
{
    const node *n = &p->nodes[index];
    if (rx->failed)
        return;
    switch (n->kind) {
    case NODE_EMPTY:
        break;
    case NODE_CHAR:
        emit(rx, OP_CHAR, n->c, 0);
        break;
    case NODE_CLASS:
        emit(rx, OP_CLASS, (uint32_t)n->first, (uint32_t)n->count);
        break;
    case NODE_CAT:
        for (int item = 0; item < n->count; item++)
            generate(rx, p, p->children[n->first + item]);
        break;
    case NODE_ALT: {
        size_t jumps[256];
        for (int item = 0; item < n->count; item++) {
            size_t split = 0;
            bool last = item == n->count - 1;
            if (!last)
                split = emit(rx, OP_SPLIT, (uint32_t)rx->count + 1, 0);
            generate(rx, p, p->children[n->first + item]);
            if (!last) {
                jumps[item] = emit(rx, OP_JUMP, 0, 0);
                rx->program[split].b = (uint32_t)rx->count;
            }
        }
        for (int item = 0; item < n->count - 1; item++)
            rx->program[jumps[item]].a = (uint32_t)rx->count;
        break;
    }
    case NODE_REPEAT: {
        for (int copy = 0; copy < n->minimum; copy++)
            generate(rx, p, n->child);
        if (n->maximum == UNBOUNDED) {
            size_t split = emit(rx, OP_SPLIT, (uint32_t)rx->count + 1, 0);
            generate(rx, p, n->child);
            emit(rx, OP_JUMP, (uint32_t)split, 0);
            rx->program[split].b = (uint32_t)rx->count;
        } else {
            size_t splits[MAX_REPEAT];
            int optional = n->maximum - n->minimum;
            for (int copy = 0; copy < optional; copy++) {
                splits[copy] = emit(rx, OP_SPLIT, (uint32_t)rx->count + 1, 0);
                generate(rx, p, n->child);
            }
            for (int copy = 0; copy < optional; copy++)
                rx->program[splits[copy]].b = (uint32_t)rx->count;
        }
        break;
    }
    }
}

/* Follow jumps and splits from `pc`; append the instructions that wait for a
   character to `list`. Returns true when the match instruction is reachable. */
static bool follow(mute_rx *rx, uint16_t *list, size_t *count, size_t pc)
{
    bool matched = false;
    size_t depth = 0;
    rx->stack[depth++] = (uint16_t)pc;
    while (depth) {
        pc = rx->stack[--depth];
        for (;;) {
            if (rx->seen[pc] == rx->generation)
                break;
            rx->seen[pc] = rx->generation;
            const instruction *in = &rx->program[pc];
            if (in->op == OP_JUMP) {
                pc = in->a;
            } else if (in->op == OP_SPLIT) {
                rx->stack[depth++] = (uint16_t)in->b;
                pc = in->a;
            } else {
                if (in->op == OP_MATCH)
                    matched = true;
                else
                    list[(*count)++] = (uint16_t)pc;
                break;
            }
        }
    }
    return matched;
}

static void next_generation(mute_rx *rx)
{
    if (++rx->generation == 0) {
        memset(rx->seen, 0, rx->count * sizeof(uint32_t));
        rx->generation = 1;
    }
}

mute_rx *mute_rx_compile(const char *pattern)
{
    size_t bytes = strlen(pattern);
    if (!mute_utf8_valid(pattern, bytes))
        return NULL;
    mute_text decoded = {0};
    mute_utf8_decode(pattern, bytes, &decoded);
    parser p = {.pattern = decoded.data, .length = decoded.length};
    int root = parse_alternation(&p, 0);
    if (more(&p))
        p.failed = true;   /* an unbalanced ")" */
    mute_rx *rx = mute_alloc(sizeof(*rx));
    memset(rx, 0, sizeof(*rx));
    if (!p.failed) {
        generate(rx, &p, root);
        emit(rx, OP_MATCH, 0, 0);
    }
    bool failed = p.failed || rx->failed;
    if (!failed) {
        rx->ranges = p.ranges;
        p.ranges = NULL;
        rx->seen = mute_alloc(rx->count * sizeof(uint32_t));
        memset(rx->seen, 0, rx->count * sizeof(uint32_t));
        rx->current = mute_alloc(rx->count * sizeof(uint16_t));
        rx->next = mute_alloc(rx->count * sizeof(uint16_t));
        rx->stack = mute_alloc((rx->count + 1) * sizeof(uint16_t));
        rx->start = mute_alloc(rx->count * sizeof(uint16_t));
        next_generation(rx);
        rx->start_matches = follow(rx, rx->start, &rx->start_count, 0);
    }
    free(p.nodes);
    free(p.children);
    free(p.ranges);
    mute_text_free(&decoded);
    if (failed) {
        mute_rx_free(rx);
        return NULL;
    }
    return rx;
}

void mute_rx_free(mute_rx *rx)
{
    if (!rx)
        return;
    free(rx->program);
    free(rx->ranges);
    free(rx->seen);
    free(rx->current);
    free(rx->next);
    free(rx->stack);
    free(rx->start);
    free(rx);
}

static bool accepts(const mute_rx *rx, const instruction *in, mute_char c)
{
    if (in->op == OP_CHAR)
        return in->a == c;
    const mute_char *range = rx->ranges + (size_t)in->a * 2;
    for (uint32_t index = 0; index < in->b; index++, range += 2)
        if (c >= range[0] && c <= range[1])
            return true;
    return false;
}

bool mute_rx_fullmatch(mute_rx *rx, const mute_char *text, size_t length)
{
    const uint16_t *threads = rx->start;
    size_t thread_count = rx->start_count;
    bool matched = rx->start_matches;
    uint16_t *spare = rx->current, *other = rx->next;
    for (size_t position = 0; position < length; position++) {
        if (!thread_count)
            return false;
        mute_char c = text[position];
        size_t produced = 0;
        matched = false;
        next_generation(rx);
        for (size_t thread = 0; thread < thread_count; thread++) {
            size_t pc = threads[thread];
            if (accepts(rx, &rx->program[pc], c) && follow(rx, spare, &produced, pc + 1))
                matched = true;
        }
        threads = spare;
        thread_count = produced;
        uint16_t *swap = spare;
        spare = other;
        other = swap;
    }
    return matched;
}
