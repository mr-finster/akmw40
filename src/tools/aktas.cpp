#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../host/game.h"
#include "ak_syms.h"

namespace {
struct Node {
    enum Kind { Num, Byte, Word, Frame, Wp, Stage, Togo, FlowV, Un, Bin, Fn } kind = Num;
    int64_t v = 0;
    std::string op;
    std::unique_ptr<Node> a, b;
};
using Defs = std::map<std::string, std::string>;
int64_t g_wp = 0, g_togo = 0, g_stage = 0;
int64_t g_flow = 0;

struct Parser {
    const std::string& s;
    const Defs& defs;
    size_t i = 0;
    int depth = 0;
    [[noreturn]] void fail(const char* why) const {
        fprintf(stderr, "aktas: %s in \"%s\" at %zu\n", why, s.c_str(), i);
        exit(2);
    }
    void ws() { while (i < s.size() && isspace(uint8_t(s[i]))) i++; }
    bool eat(const char* t) {
        ws();
        const size_t n = strlen(t);
        if (s.compare(i, n, t) != 0) return false;
        if (n == 1 && i + 1 < s.size()) {
            const char c = s[i], d = s[i + 1];
            if ((c == '<' || c == '>') && (d == c || d == '=')) return false;
            if ((c == '&' || c == '|') && d == c) return false;
            if ((c == '=' || c == '!') && d == '=') return false;
        }
        i += n;
        return true;
    }
    std::unique_ptr<Node> num(int64_t v) {
        auto n = std::make_unique<Node>();
        n->v = v;
        return n;
    }
    std::unique_ptr<Node> bin(const char* op, std::unique_ptr<Node> a, std::unique_ptr<Node> b) {
        auto n = std::make_unique<Node>();
        n->kind = Node::Bin, n->op = op, n->a = std::move(a), n->b = std::move(b);
        return n;
    }
    std::unique_ptr<Node> primary() {
        ws();
        if (i >= s.size()) fail("an end too soon");
        if (eat("(")) {
            auto n = expr();
            if (!eat(")")) fail("no )");
            return n;
        }
        if (s[i] == '[' || s[i] == '{') {
            const char close = s[i] == '[' ? ']' : '}';
            auto n = std::make_unique<Node>();
            n->kind = s[i] == '[' ? Node::Byte : Node::Word;
            i++;
            char* e = nullptr;
            n->v = long(strtoul(s.c_str() + i, &e, 16));
            i = size_t(e - s.c_str());
            ws();
            if (i >= s.size() || s[i] != close) fail("no ] or }");
            i++;
            return n;
        }
        if (isdigit(uint8_t(s[i]))) {
            char* e = nullptr;
            const int64_t v = strtoll(s.c_str() + i, &e, 0);
            i = size_t(e - s.c_str());
            return num(v);
        }
        if (isalpha(uint8_t(s[i])) || s[i] == '_') {
            size_t j = i;
            while (j < s.size() && (isalnum(uint8_t(s[j])) || s[j] == '_')) j++;
            const std::string name = s.substr(i, j - i);
            i = j;
            if (name == "f" || name == "wp" || name == "stage" || name == "togo" || name == "flow") {
                auto n = std::make_unique<Node>();
                n->kind = name == "f" ? Node::Frame : name == "wp" ? Node::Wp : name == "stage" ? Node::Stage : name == "togo" ? Node::Togo : Node::FlowV;
                return n;
            }
            if (name == "sx" || name == "sw" || name == "abs" || name == "min" || name == "max") {
                if (!eat("(")) fail("no ( after a function");
                auto n = std::make_unique<Node>();
                n->kind = Node::Fn, n->op = name, n->a = expr();
                if (name == "min" || name == "max") {
                    if (!eat(",")) fail("min and max take two");
                    n->b = expr();
                }
                if (!eat(")")) fail("no )");
                return n;
            }
            auto d = defs.find(name);
            if (d == defs.end()) fail(("no such name: " + name).c_str());
            if (++depth > 40) fail("names that name themselves");
            Parser p{d->second, defs};
            p.depth = depth;
            auto n = p.expr();
            p.ws();
            if (p.i != d->second.size()) p.fail("something after the end");
            depth--;
            return n;
        }
        fail("what's this");
    }
    std::unique_ptr<Node> unary() {
        if (eat("-") || eat("!")) {
            auto n = std::make_unique<Node>();
            n->kind = Node::Un, n->op = std::string(1, s[i - 1]), n->a = unary();
            return n;
        }
        return primary();
    }
    std::unique_ptr<Node> level(int lv) {
        static const std::vector<std::vector<const char*>> ops = {
            {"||"}, {"&&"}, {"|"}, {"^"}, {"&"}, {"==", "!="}, {"<=", ">=", "<", ">"}, {"<<", ">>"}, {"+", "-"}, {"*", "/", "%"}};
        if (lv == int(ops.size())) return unary();
        auto a = level(lv + 1);
        for (;;) {
            bool got = false;
            for (const char* op : ops[size_t(lv)])
                if (eat(op)) {
                    a = bin(op, std::move(a), level(lv + 1));
                    got = true;
                    break;
                }
            if (!got) return a;
        }
    }
    std::unique_ptr<Node> expr() { return level(0); }
};

struct Expr {
    std::unique_ptr<Node> root;
    std::string text;
    explicit operator bool() const { return bool(root); }
};
Expr compile(const std::string& s, const Defs& defs) {
    Expr e;
    e.text = s;
    Parser p{s, defs};
    e.root = p.expr();
    p.ws();
    if (p.i != s.size()) p.fail("something after the end");
    return e;
}
int64_t eval(const Node* n, const uint8_t* ram, int64_t frame) {
    switch (n->kind) {
    case Node::Num: return n->v;
    case Node::Byte: return ram[n->v & 0x1fff];
    case Node::Word: return ram[n->v & 0x1fff] | ram[(n->v + 1) & 0x1fff] << 8;
    case Node::Frame: return frame;
    case Node::Wp: return g_wp;
    case Node::Stage: return g_stage;
    case Node::Togo: return g_togo;
    case Node::FlowV: return g_flow;
    case Node::Un: {
        const int64_t a = eval(n->a.get(), ram, frame);
        return n->op == "-" ? -a : !a;
    }
    case Node::Fn: {
        const int64_t a = eval(n->a.get(), ram, frame);
        if (n->op == "sx") return int8_t(a);
        if (n->op == "sw") return int16_t(a);
        if (n->op == "abs") return a < 0 ? -a : a;
        const int64_t b = eval(n->b.get(), ram, frame);
        return n->op == "min" ? std::min(a, b) : std::max(a, b);
    }
    case Node::Bin: {
        const std::string& o = n->op;
        const int64_t a = eval(n->a.get(), ram, frame);
        if (o == "&&") return a && eval(n->b.get(), ram, frame);
        if (o == "||") return a || eval(n->b.get(), ram, frame);
        const int64_t b = eval(n->b.get(), ram, frame);
        if (o == "+") return a + b;
        if (o == "-") return a - b;
        if (o == "*") return a * b;
        if (o == "/") return b ? a / b : 0;
        if (o == "%") return b ? a % b : 0;
        if (o == "&") return a & b;
        if (o == "|") return a | b;
        if (o == "^") return a ^ b;
        if (o == "<<") return a << b;
        if (o == ">>") return a >> b;
        if (o == "<") return a < b;
        if (o == "<=") return a <= b;
        if (o == ">") return a > b;
        if (o == ">=") return a >= b;
        if (o == "==") return a == b;
        return a != b;
    }
    }
    return 0;
}
int64_t eval(const Expr& e, const uint8_t* ram, int64_t frame) { return eval(e.root.get(), ram, frame); }

std::string hexa(unsigned a) {
    char b[16];
    snprintf(b, sizeof b, "%04x", a & 0xffff);
    return b;
}
Defs builtin_defs() {
    Defs d;
    d["level"] = "[" + hexa(sym::v_level) + "]";
    d["gs"] = "([" + hexa(sym::v_gameState) + "] & 15)";
    d["lives"] = "[" + hexa(sym::v_lives) + "]";
    d["ast"] = "[" + hexa(sym::v_alex + 0x1a) + "]";
    d["dying"] = "(ast == 15 || gs == 6)";
    d["sx8"] = "[" + hexa(sym::v_alex + 0x0c) + "]";
    d["sy8"] = "[" + hexa(sym::v_alex + 0x0e) + "]";
    d["hs"] = "[" + hexa(sym::v_horizontalScreenNumber) + "]";
    d["vs"] = "[" + hexa(sym::v_verticalScreenNumber) + "]";
    return d;
}
void read_defs(const std::string& path, Defs& d) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) {
        fprintf(stderr, "aktas: can't read %s\n", path.c_str());
        exit(2);
    }
    char line[2000];
    while (fgets(line, sizeof line, f)) {
        std::string s = line;
        if (const size_t h = s.find('#'); h != std::string::npos) s.resize(h);
        const size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        auto trim = [](std::string t) {
            while (!t.empty() && isspace(uint8_t(t.back()))) t.pop_back();
            size_t k = 0;
            while (k < t.size() && isspace(uint8_t(t[k]))) k++;
            return t.substr(k);
        };
        const std::string name = trim(s.substr(0, eq)), val = trim(s.substr(eq + 1));
        if (!name.empty() && !val.empty()) d[name] = "(" + val + ")";
    }
    fclose(f);
}

uint8_t pad_of(const std::string& s) {
    uint8_t p = 0;
    for (char c : s) {
        switch (c) {
        case 'U': p |= sms::kUp; break;
        case 'D': p |= sms::kDown; break;
        case 'L': p |= sms::kLeft; break;
        case 'R': p |= sms::kRight; break;
        case '1': p |= sms::kB1; break;
        case '2': p |= sms::kB2; break;
        case 'P': p |= 0x80; break;
        case '-': break;
        default:
            fprintf(stderr, "aktas: what button is %c\n", c);
            exit(2);
        }
    }
    return p;
}
std::string pad_name(uint8_t p) {
    std::string s;
    const char* n = "UDLR12";
    for (int b = 0; b < 6; b++)
        if (p & (1 << b)) s += n[b];
    if (p & 0x80) s += 'P';
    return s.empty() ? "-" : s;
}
void step(game::Game& g, uint8_t p) {
    g.frame(p & 0x3f, 0, (p & 0x80) != 0);
    g.m.audio.clear();
}
uint64_t ram_hash(const uint8_t* r) {
    uint64_t h = 0xcbf29ce484222325ULL;
    for (size_t i = 0; i < 0x2000; i += 8) {
        uint64_t w;
        memcpy(&w, r + i, 8);
        h = (h ^ w) * 0x100000001b3ULL;
        h ^= h >> 29;
    }
    return h;
}
bool write_file(const std::string& p, const std::vector<uint8_t>& d) {
    FILE* f = fopen(p.c_str(), "wb");
    if (!f) return false;
    const bool ok = fwrite(d.data(), 1, d.size(), f) == d.size();
    fclose(f);
    return ok;
}

struct Route {
    struct Box {
        int64_t x0, y0, x1, y1;
    };
    std::vector<Box> boxes;
    double sx = 2, sd = 4, su = 2.5;
    bool read(const std::string& path) {
        FILE* f = fopen(path.c_str(), "r");
        if (!f) return false;
        char line[400];
        while (fgets(line, sizeof line, f)) {
            if (char* h = strchr(line, '#')) *h = 0;
            double a, b, c, d;
            if (sscanf(line, "%lf %lf %lf %lf", &a, &b, &c, &d) == 4)
                boxes.push_back({int64_t(std::min(a, c) * 256), int64_t(std::min(b, d) * 256), int64_t(std::max(a, c) * 256), int64_t(std::max(b, d) * 256)});
        }
        fclose(f);
        return true;
    }
    int advance(int wp, int64_t x, int64_t y) const {
        while (wp < int(boxes.size()) && x >= boxes[size_t(wp)].x0 && x <= boxes[size_t(wp)].x1 && y >= boxes[size_t(wp)].y0 && y <= boxes[size_t(wp)].y1) wp++;
        return wp;
    }
    int64_t togo(int wp, int64_t x, int64_t y) const {
        double t = 0;
        for (size_t i = size_t(wp); i < boxes.size(); i++) {
            const Box& b = boxes[i];
            const int64_t nx = std::clamp(x, b.x0, b.x1), ny = std::clamp(y, b.y0, b.y1);
            const double dx = double(nx > x ? nx - x : x - nx) / 256, dy = double(ny - y) / 256;
            t += std::max(dx / sx, dy >= 0 ? dy / sd : -dy / su);
            x = nx, y = ny;
        }
        return int64_t(t * 256);
    }
};

struct Flow {
    int W = 0, H = 0;
    std::vector<uint8_t> kind;
    std::vector<float> d;
    double ca = 4, cd = 2, cu = 3.2, cb = 3;
    int bw = 2, bh = 3;
    bool water = false;
    bool on() const { return W > 0; }
    bool read(const std::string& path) {
        FILE* f = fopen(path.c_str(), "r");
        if (!f) return false;
        std::vector<char> line(1 << 16);
        while (fgets(line.data(), int(line.size()), f)) {
            int w = 0;
            for (char* t = strtok(line.data(), " \n"); t; t = strtok(nullptr, " \n")) {
                const unsigned v = unsigned(strtoul(t, nullptr, 16));
                const unsigned at = v >> 8;
                kind.push_back(v == 0xffff ? 2 : !(at & 0x80) ? (water && !(at & 0x20) ? 2 : 0) : (at & 0x40) ? 1 : 2);
                w++;
            }
            if (!w) continue;
            if (!W) W = w;
            if (w != W) {
                fclose(f);
                return false;
            }
            H++;
        }
        fclose(f);
        return W > 2 && H > 3;
    }
    int k(int c, int r) const { return c < 0 || r < 0 || c >= W || r >= H ? 2 : kind[size_t(r) * size_t(W) + size_t(c)]; }
    bool body_ok(int c, int r) const {
        for (int y = 0; y < bh; y++)
            for (int x = 0; x < bw; x++)
                if (k(c + x, r + y) == 2) return false;
        return true;
    }
    void solve(int gx0, int gy0, int gx1, int gy1) {
        const float INF = 1e30f;
        d.assign(size_t(W) * size_t(H), INF);
        using QE = std::pair<float, int>;
        std::vector<QE> heap;
        auto push = [&](float v, int c, int r) {
            if (c < 0 || r < 0 || c >= W || r >= H || !body_ok(c, r)) return;
            float& at = d[size_t(r) * size_t(W) + size_t(c)];
            if (v < at) at = v, heap.push_back({v, r * W + c}), std::push_heap(heap.begin(), heap.end(), std::greater<QE>());
        };
        for (int r = gy0 / 8; r <= gy1 / 8; r++)
            for (int c = gx0 / 8; c <= gx1 / 8; c++) push(0, c, r);
        auto brk = [&](int c, int r) { return k(c, r) == 1 ? float(cb) : 0.f; };
        while (!heap.empty()) {
            std::pop_heap(heap.begin(), heap.end(), std::greater<QE>());
            const QE e = heap.back();
            heap.pop_back();
            const int c = e.second % W, r = e.second / W;
            if (e.first > d[size_t(e.second)]) continue;
            float into_l = 0, into_r = 0, into_t = 0, into_b = 0;
            for (int y = 0; y < bh; y++) into_l += brk(c, r + y), into_r += brk(c + bw - 1, r + y);
            for (int x = 0; x < bw; x++) into_t += brk(c + x, r), into_b += brk(c + x, r + bh - 1);
            push(e.first + float(ca) + into_l, c + 1, r);
            push(e.first + float(ca) + into_r, c - 1, r);
            if (into_b == 0) push(e.first + float(cd), c, r - 1);
            if (into_t == 0) push(e.first + float(cu), c, r + 1);
            auto open = [&](int cc, int rr) {
                if (!body_ok(cc, rr)) return false;
                for (int y = 0; y < bh; y++)
                    for (int x = 0; x < bw; x++)
                        if (k(cc + x, rr + y) != 0) return false;
                return true;
            };
            if (open(c, r)) {
                const float diag = float(std::max(ca, cd)), diag2 = float(std::max(ca, 2 * cd));
                for (int sx = -1; sx <= 1; sx += 2) {
                    if (open(c + sx, r - 1) && open(c, r - 1) && open(c + sx, r)) push(e.first + diag, c + sx, r - 1);
                    if (open(c + sx, r - 2) && open(c + sx, r - 1) && open(c, r - 1)) push(e.first + diag2, c + sx, r - 2);
                }
            }
        }
    }
    int64_t at(int64_t x, int64_t y) const {
        const double fx = double(x) / 2048.0, fy = double(y) / 2048.0;
        const int c0 = int(std::floor(fx)), r0 = int(std::floor(fy));
        const double ux = fx - c0, uy = fy - r0;
        double sum = 0, wsum = 0;
        for (int j = 0; j < 2; j++)
            for (int i = 0; i < 2; i++) {
                const int c = c0 + i, r = r0 + j;
                if (c < 0 || r < 0 || c >= W || r >= H) continue;
                const float v = d[size_t(r) * size_t(W) + size_t(c)];
                const double w = (i ? ux : 1 - ux) * (j ? uy : 1 - uy);
                if (v < 1e29f && w > 1e-9) sum += w * v, wsum += w;
            }
        return wsum > 0 ? int64_t(sum / wsum * 256) : 1000000000;
    }
};

struct Lite {
    static size_t vdp_n() { return offsetof(sms::Vdp, fb); }
    static size_t size() {
        return sizeof(Z80) + vdp_n() + sizeof(uint32_t) + 0x2000 + 3 + 3 + 1 + 2 * sizeof(int) + sizeof(uint64_t);
    }
    static void take(const game::Game& g, uint8_t* o) {
        const sms::Machine& m = g.m;
        auto put = [&](const void* p, size_t n) { memcpy(o, p, n), o += n; };
        put(&m.z, sizeof m.z), put(&m.vdp, vdp_n()), put(&m.vdp.frames, sizeof(uint32_t)), put(m.ram, 0x2000), put(m.bank, 3);
        put(&m.mapper_ctl, 1), put(&m.io_ctl, 1), put(&m.mem_ctl, 1);
        const uint8_t pw = m.pause_was;
        put(&pw, 1), put(&m.line, sizeof(int)), put(&m.cpu_lines_ahead, sizeof(int)), put(&m.frame_count, sizeof(uint64_t));
    }
    static void put_back(game::Game& g, const uint8_t* i) {
        sms::Machine& m = g.m;
        auto get = [&](void* p, size_t n) { memcpy(p, i, n), i += n; };
        get(&m.z, sizeof m.z), get(&m.vdp, vdp_n()), get(&m.vdp.frames, sizeof(uint32_t)), get(m.ram, 0x2000), get(m.bank, 3);
        get(&m.mapper_ctl, 1), get(&m.io_ctl, 1), get(&m.mem_ctl, 1);
        uint8_t pw = 0;
        get(&pw, 1), m.pause_was = pw != 0;
        get(&m.line, sizeof(int)), get(&m.cpu_lines_ahead, sizeof(int)), get(&m.frame_count, sizeof(uint64_t));
        m.map();
    }
};

struct Cand {
    uint64_t hash;
    int64_t score, bucket, tie;
    uint8_t goal, dead, pad, pad_[5];
};

}

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "aktas run|search ... (see the top of src/tools/aktas.cpp)\n");
        return 2;
    }
    const std::string mode = argv[1];
    std::string rom_path, state, movie_in, out, save, prefix, goal_s, score_s, bucket_s, dead_s = "dying", tie_s, until_s, print_s;
    std::string acts_s = "R,R1,R2,R12,-,L,1,2";
    std::string route_s, wx_s = "wx", wy_s = "wy";
    Route route;
    Flow flow;
    std::string flow_s, flow_goal_s, stages_s;
    std::vector<Flow> fields;
    std::vector<int64_t> rest;
    std::vector<Expr> stages;
    std::string follow_s;
    std::vector<uint8_t> follow;
    std::vector<std::pair<unsigned, unsigned>> pokes;
    bool boot = false;
    int frames = -1, every = 1, per = 4, beam = 2000, hold = 1, max_frames = 20000, jobs = int(sysconf(_SC_NPROCESSORS_ONLN));
    int64_t window = -1;
    int report = 60;
    Defs defs = builtin_defs();
    for (int i = 2; i < argc; i++) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) {
                fprintf(stderr, "aktas: %s needs a value\n", a.c_str());
                exit(2);
            }
            return argv[++i];
        };
        if (a == "--rom") rom_path = next();
        else if (a == "--state") state = next();
        else if (a == "--boot") boot = true;
        else if (a == "--movie") movie_in = next();
        else if (a == "--frames") frames = atoi(next().c_str());
        else if (a == "--save") save = next();
        else if (a == "--print") print_s = next();
        else if (a == "--every") every = std::max(1, atoi(next().c_str()));
        else if (a == "--until") until_s = next();
        else if (a == "--goal") goal_s = next();
        else if (a == "--score") score_s = next();
        else if (a == "--bucket") bucket_s = next();
        else if (a == "--dead") dead_s = next();
        else if (a == "--tie") tie_s = next();
        else if (a == "--per") per = std::max(1, atoi(next().c_str()));
        else if (a == "--beam") beam = std::max(1, atoi(next().c_str()));
        else if (a == "--acts") acts_s = next();
        else if (a == "--hold") hold = std::max(1, atoi(next().c_str()));
        else if (a == "--max") max_frames = atoi(next().c_str());
        else if (a == "--window") window = atoll(next().c_str());
        else if (a == "--route") route_s = next();
        else if (a == "--wx") wx_s = next();
        else if (a == "--wy") wy_s = next();
        else if (a == "--speeds") {
            if (sscanf(next().c_str(), "%lf,%lf,%lf", &route.sx, &route.sd, &route.su) != 3) {
                fprintf(stderr, "aktas: --speeds ACROSS,DOWN,UP\n");
                return 2;
            }
        }
        else if (a == "--follow") follow_s = next();
        else if (a == "--poke") {
            unsigned ad = 0, v = 0;
            if (sscanf(next().c_str(), "%x:%x", &ad, &v) != 2) {
                fprintf(stderr, "aktas: --poke ADDR:VALUE (hex)\n");
                return 2;
            }
            pokes.push_back({ad, v});
        }
        else if (a == "--flow") flow_s = next();
        else if (a == "--flow-goal") flow_goal_s = next();
        else if (a == "--stages") stages_s = next();
        else if (a == "--flow-water") flow.water = true;
        else if (a == "--flow-body") {
            if (sscanf(next().c_str(), "%d,%d", &flow.bw, &flow.bh) != 2) {
                fprintf(stderr, "aktas: --flow-body CELLS_ACROSS,CELLS_DOWN\n");
                return 2;
            }
        }
        else if (a == "--flow-cost") {
            if (sscanf(next().c_str(), "%lf,%lf,%lf,%lf", &flow.ca, &flow.cd, &flow.cu, &flow.cb) != 4) {
                fprintf(stderr, "aktas: --flow-cost ACROSS,DOWN,UP,BREAK\n");
                return 2;
            }
        }
        else if (a == "--report") report = std::max(1, atoi(next().c_str()));
        else if (a == "--jobs") jobs = std::max(1, atoi(next().c_str()));
        else if (a == "--out") out = next();
        else if (a == "--prefix") prefix = next();
        else if (a == "--defs") read_defs(next(), defs);
        else {
            fprintf(stderr, "aktas: what's %s?\n", a.c_str());
            return 2;
        }
    }
    std::vector<uint8_t> rom;
    if (game::read_rom(rom_path, rom) != game::RomRead::ok) {
        fprintf(stderr, "aktas: can't read the ROM %s\n", rom_path.c_str());
        return 1;
    }
    game::Game g;
    std::string err;
    if (!g.load(rom, &err)) {
        fprintf(stderr, "aktas: %s\n", err.c_str());
        return 1;
    }
    g.build = false;
    g.rewind_on = false;
    if (!state.empty()) {
        if (!g.load_state(state, &err)) {
            fprintf(stderr, "aktas: can't load %s: %s\n", state.c_str(), err.c_str());
            return 1;
        }
    } else if (!boot) {
        fprintf(stderr, "aktas: --state S or --boot\n");
        return 2;
    }
    for (const auto& k : pokes) g.m.ram[k.first & 0x1fff] = uint8_t(k.second);
    std::vector<uint8_t> movie;
    if (!movie_in.empty() && !game::read_file(movie_in, movie)) {
        fprintf(stderr, "aktas: can't read %s\n", movie_in.c_str());
        return 1;
    }
    const uint8_t* ram = g.m.ram;
    Expr wx_e, wy_e;
    if (!route_s.empty()) {
        if (!route.read(route_s)) {
            fprintf(stderr, "aktas: can't read the route %s\n", route_s.c_str());
            return 1;
        }
    }
    if (!flow_s.empty()) {
        if (!flow.read(flow_s)) {
            fprintf(stderr, "aktas: can't read the map %s (akrun --dump-map's .txt)\n", flow_s.c_str());
            return 1;
        }
        std::vector<std::pair<int64_t, int64_t>> mid;
        for (size_t p = 0; p <= flow_goal_s.size();) {
            size_t q = flow_goal_s.find(';', p);
            if (q == std::string::npos) q = flow_goal_s.size();
            int a, b, c, d;
            if (sscanf(flow_goal_s.substr(p, q - p).c_str(), "%d,%d,%d,%d", &a, &b, &c, &d) != 4) {
                fprintf(stderr, "aktas: --flow-goal x0,y0,x1,y1[;x0,y0,x1,y1...]\n");
                return 1;
            }
            fields.push_back(flow);
            fields.back().solve(a, b, c, d);
            mid.push_back({int64_t(a + c) * 128, int64_t(b + d) * 128});
            p = q + 1;
        }
        rest.assign(fields.size(), 0);
        for (int k = int(fields.size()) - 2; k >= 0; k--)
            rest[size_t(k)] = rest[size_t(k) + 1] + fields[size_t(k) + 1].at(mid[size_t(k)].first, mid[size_t(k)].second);
        flow.W = fields[0].W;
    }
    for (size_t p = 0; p < stages_s.size();) {
        size_t q = stages_s.find(';', p);
        if (q == std::string::npos) q = stages_s.size();
        stages.push_back(compile(stages_s.substr(p, q - p), defs));
        p = q + 1;
    }
    if (!route_s.empty() || flow.on()) wx_e = compile(wx_s, defs), wy_e = compile(wy_s, defs);
    auto track = [&](int place, int64_t frame) {
        int st = place >> 8, wp = place & 255;
        while (st < int(stages.size()) && eval(stages[size_t(st)], ram, frame)) st++;
        g_stage = st;
        if (!route.boxes.empty() || flow.on()) {
            const int64_t x = eval(wx_e, ram, frame), y = eval(wy_e, ram, frame);
            if (flow.on()) {
                const size_t k = std::min(size_t(st), fields.size() - 1);
                g_flow = fields[k].at(x, y) + rest[k];
            }
            if (!route.boxes.empty()) wp = route.advance(wp, x, y), g_togo = route.togo(wp, x, y);
        }
        g_wp = wp;
        return st << 8 | wp;
    };

    if (mode == "run") {
        std::vector<Expr> prints;
        std::vector<std::string> names;
        for (size_t p = 0; p < print_s.size();) {
            size_t q = print_s.find(',', p);
            int d = 0;
            for (q = p; q < print_s.size(); q++) {
                if (print_s[q] == '(') d++;
                else if (print_s[q] == ')') d--;
                else if (print_s[q] == ',' && d == 0) break;
            }
            names.push_back(print_s.substr(p, q - p));
            prints.push_back(compile(names.back(), defs));
            p = q + 1;
        }
        Expr until;
        if (!until_s.empty()) until = compile(until_s, defs);
        const int n = frames >= 0 ? frames : int(movie.size());
        if (!prints.empty()) {
            printf("frame pad");
            for (const auto& s : names) printf(" %s", s.c_str());
            printf("\n");
        }
        int f = 0, run_wp = 0;
        for (; f < n; f++) {
            const uint8_t p = size_t(f) < movie.size() ? movie[size_t(f)] : 0;
            step(g, p);
            run_wp = track(run_wp, f + 1);
            if (!prints.empty() && (f % every == 0 || f == n - 1)) {
                printf("%d %s", f, pad_name(p).c_str());
                for (const auto& e : prints) printf(" %lld", (long long)eval(e, ram, f + 1));
                printf("\n");
            }
            if (until && eval(until, ram, f + 1)) {
                printf("until: holds after frame %d (%d frames run)\n", f, f + 1);
                f++;
                break;
            }
        }
        if (!save.empty() && !g.save_state(save, &err)) {
            fprintf(stderr, "aktas: can't save %s: %s\n", save.c_str(), err.c_str());
            return 1;
        }
        fprintf(stderr, "aktas: %d frames run\n", f);
        return 0;
    }
    if (mode == "bench") {
        for (uint8_t p : movie) step(g, p);
        std::vector<uint8_t> s0, s1;
        g.snapshot(s0);
        auto now = [] { return std::chrono::steady_clock::now(); };
        auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        const int N = 5000;
        auto t0 = now();
        for (int k = 0; k < N; k++) g.restore(s0);
        auto t1 = now();
        for (int k = 0; k < N; k++) g.snapshot(s1);
        auto t2 = now();
        for (int k = 0; k < N; k++) step(g, sms::kRight);
        auto t3 = now();
        uint64_t h = 0;
        for (int k = 0; k < N; k++) h ^= ram_hash(ram) + uint64_t(k);
        auto t4 = now();
        {
            std::vector<uint8_t> l(Lite::size());
            g.restore(s0);
            for (int k = 0; k < 600; k++) step(g, k % 40 < 20 ? sms::kRight : sms::kRight | sms::kB2);
            const uint64_t want = ram_hash(ram);
            g.restore(s0);
            Lite::take(g, l.data());
            for (int k = 0; k < 50; k++) step(g, sms::kLeft);
            g.m.unseen = getenv("AKTAS_SEEN") == nullptr;
            Lite::put_back(g, l.data());
            auto a0 = now();
            for (int k = 0; k < 600; k++) step(g, k % 40 < 20 ? sms::kRight : sms::kRight | sms::kB2);
            auto a1 = now();
            printf("the lite state (%zu bytes): 600 frames from it %s (%.4f ms a frame, unseen %d)\n", l.size(),
                   ram_hash(ram) == want ? "the same RAM as from the whole one" : "NOT THE SAME", ms(a0, a1) / 600, int(g.m.unseen));
            auto b0 = now();
            for (int k = 0; k < N; k++) Lite::put_back(g, l.data());
            auto b1 = now();
            for (int k = 0; k < N; k++) Lite::take(g, l.data());
            auto b2 = now();
            printf("lite: put back %.4f ms, take %.4f ms\n", ms(b0, b1) / N, ms(b1, b2) / N);
            g.m.unseen = false;
        }
        {
            std::vector<uint8_t> l(Lite::size());
            g.restore(s0);
            g.m.unseen = getenv("AKTAS_SEEN") == nullptr;
            Lite::take(g, l.data());
            for (int k = 0; k < 60; k++) {
                Lite::put_back(g, l.data());
                step(g, sms::kRight);
                Lite::take(g, l.data());
            }
            printf("a state put back each frame, 60 frames right: x %d\n", ram[0x30c]);
            g.restore(s0);
            for (int k = 0; k < 60; k++) step(g, sms::kRight);
            printf("played straight: x %d\n", ram[0x30c]);
            g.m.unseen = false;
        }
        printf("a state %zu bytes; restore %.4f ms, snapshot %.4f ms, frame %.4f ms, hash %.4f ms (%llx)\n", s0.size(), ms(t0, t1) / N,
               ms(t1, t2) / N, ms(t2, t3) / N, ms(t3, t4) / N, (unsigned long long)h);
        return 0;
    }
    if (mode != "search") {
        fprintf(stderr, "aktas: run or search\n");
        return 2;
    }
    if (goal_s.empty() || score_s.empty() || out.empty()) {
        fprintf(stderr, "aktas search: --goal, --score and --out are needed\n");
        return 2;
    }
    const Expr goal = compile(goal_s, defs), score = compile(score_s, defs), dead = compile(dead_s, defs);
    Expr bucket, tie;
    if (!bucket_s.empty()) bucket = compile(bucket_s, defs);
    if (!tie_s.empty()) tie = compile(tie_s, defs);
    std::vector<uint8_t> acts;
    for (size_t p = 0; p <= acts_s.size();) {
        size_t q = acts_s.find(',', p);
        if (q == std::string::npos) q = acts_s.size();
        acts.push_back(pad_of(acts_s.substr(p, q - p)));
        p = q + 1;
    }
    if (!follow_s.empty()) {
        if (!game::read_file(follow_s, follow)) {
            fprintf(stderr, "aktas: can't read %s\n", follow_s.c_str());
            return 1;
        }
        acts = {0, 0x80};
        hold = 1;
    }
    const int A = int(acts.size());
    std::error_code ec;
    std::filesystem::create_directories(out, ec);
    FILE* log = fopen((out + "/log.txt").c_str(), "w");
    auto say = [&](const char* fmt, auto... args) {
        printf(fmt, args...), printf("\n"), fflush(stdout);
        if (log) fprintf(log, fmt, args...), fprintf(log, "\n"), fflush(log);
    };
    for (uint8_t p : movie) step(g, p);
    std::vector<uint8_t> snap;
    g.snapshot(snap);
    const bool pause_was0 = g.m.pause_was;
    const size_t LZ = Lite::size(), SZ = LZ + sizeof(int);
    say("aktas: start after %zu frames of the given movie; %d pads a step, held %d; beam %d, %d a bucket, %d workers", movie.size(), A, hold,
        beam, per, jobs);
    say("goal: %s\nscore: %s\nbucket: %s", goal_s.c_str(), score_s.c_str(), bucket_s.empty() ? "(none)" : bucket_s.c_str());

    const size_t cap = size_t(beam) * size_t(A);
    auto shared = [](size_t n) { return mmap(nullptr, n, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); };
    uint8_t* cur = static_cast<uint8_t*>(shared(size_t(beam) * SZ));
    Cand* cands = static_cast<Cand*>(shared(cap * sizeof(Cand)));
    uint8_t* snaps = static_cast<uint8_t*>(shared(cap * SZ));
    struct Ctl {
        int n_cur;
        int64_t frame_no;
    };
    Ctl* ctl = static_cast<Ctl*>(shared(sizeof(Ctl)));
    if (cur == MAP_FAILED || cands == MAP_FAILED || snaps == MAP_FAILED || ctl == MAP_FAILED) {
        fprintf(stderr, "aktas: no memory for %zu states\n", cap);
        return 1;
    }
    g.m.unseen = true;
    Lite::take(g, cur);
    {
        const int wp0 = track(0, 0);
        memcpy(cur + LZ, &wp0, sizeof(int));
    }
    ctl->n_cur = 1, ctl->frame_no = 0;
    auto work = [&](int w, int W) {
        const int n = ctl->n_cur;
        const int64_t frame_no = ctl->frame_no;
        for (int j = w; j < n; j += W) {
            for (int a = 0; a < A; a++) {
                const size_t k = size_t(j) * size_t(A) + size_t(a);
                Cand& c = cands[k];
                Lite::put_back(g, cur + size_t(j) * SZ);
                int wp = 0;
                memcpy(&wp, cur + size_t(j) * SZ + LZ, sizeof(int));
                bool gl = false;
                uint8_t pad = acts[size_t(a)];
                if (!follow_s.empty()) pad |= size_t(frame_no) < follow.size() ? follow[size_t(frame_no)] & 0x7f : 0;
                for (int h = 0; h < hold && !gl; h++) {
                    step(g, pad);
                    wp = track(wp, frame_no + h + 1);
                    gl = eval(goal, ram, frame_no + h + 1) != 0;
                }
                const int64_t fr = frame_no + hold;
                c.goal = gl, c.dead = eval(dead, ram, fr) != 0, c.pad = pad;
                c.score = eval(score, ram, fr), c.bucket = bucket ? eval(bucket, ram, fr) : 0, c.tie = tie ? eval(tie, ram, fr) : 0;
                c.hash = ram_hash(ram);
                Lite::take(g, snaps + k * SZ);
                memcpy(snaps + k * SZ + LZ, &wp, sizeof(int));
            }
        }
    };
    const int W = std::max(1, jobs);
    std::vector<int> to(size_t(W), -1), from(size_t(W), -1);
    std::vector<pid_t> kids;
    for (int w = 0; w < W && W > 1; w++) {
        int a[2], b[2];
        if (pipe(a) || pipe(b)) {
            fprintf(stderr, "aktas: no pipes\n");
            return 1;
        }
        const pid_t k = fork();
        if (k == 0) {
            close(a[1]), close(b[0]);
            for (int v = 0; v < w; v++) close(to[size_t(v)]), close(from[size_t(v)]);
            char ch;
            while (read(a[0], &ch, 1) == 1) {
                work(w, W);
                if (write(b[1], &ch, 1) != 1) break;
            }
            _exit(0);
        }
        close(a[0]), close(b[1]);
        to[size_t(w)] = a[1], from[size_t(w)] = b[0], kids.push_back(k);
    }
    auto stop_workers = [&] {
        for (int w = 0; w < W && W > 1; w++) close(to[size_t(w)]), close(from[size_t(w)]);
        for (pid_t k : kids) waitpid(k, nullptr, 0);
    };
    struct Link {
        int parent;
        uint8_t pad;
    };
    std::vector<std::vector<Link>> hist;
    const auto t0 = std::chrono::steady_clock::now();
    int found = -1;
    std::vector<int> order;
    std::unordered_set<uint64_t> seen;
    std::unordered_map<int64_t, int> in_bucket;
    std::vector<uint8_t> nxt;
    uint64_t expanded = 0;
    for (int stepi = 0; ctl->frame_no < max_frames; stepi++) {
        const int n_cur = ctl->n_cur;
        if (W == 1 || n_cur * A < 32) work(0, 1);
        else {
            char ch = 1;
            bool bad = false;
            for (int w = 0; w < W; w++) bad |= write(to[size_t(w)], &ch, 1) != 1;
            for (int w = 0; w < W; w++) bad |= read(from[size_t(w)], &ch, 1) != 1;
            if (bad) {
                say("%s", "aktas: a worker failed");
                return 1;
            }
        }
        const int n_c = n_cur * A;
        expanded += uint64_t(n_c);
        for (int k = 0; k < n_c; k++)
            if (cands[k].goal && !cands[k].dead && (found < 0 || cands[k].tie > cands[found].tie)) found = k;
        if (found >= 0) {
            hist.emplace_back();
            hist.back().push_back({found / A, cands[found].pad});
            break;
        }
        order.clear();
        seen.clear();
        for (int k = 0; k < n_c; k++)
            if (!cands[k].dead && seen.insert(cands[k].hash).second) order.push_back(k);
        if (order.empty()) {
            say("aktas: every state dead at frame %lld", (long long)(ctl->frame_no + hold));
            stop_workers();
            return 1;
        }
        std::sort(order.begin(), order.end(), [&](int x, int y) {
            return cands[x].score != cands[y].score ? cands[x].score > cands[y].score : cands[x].hash < cands[y].hash;
        });
        const int64_t best = cands[order[0]].score;
        in_bucket.clear();
        nxt.clear();
        hist.emplace_back();
        int n_nxt = 0;
        for (int k : order) {
            if (n_nxt >= beam) break;
            if (window >= 0 && cands[k].score < best - window) break;
            if (bucket && ++in_bucket[cands[k].bucket] > per) continue;
            nxt.insert(nxt.end(), snaps + size_t(k) * SZ, snaps + size_t(k + 1) * SZ);
            hist.back().push_back({k / A, cands[k].pad});
            n_nxt++;
        }
        memcpy(cur, nxt.data(), nxt.size());
        ctl->n_cur = n_nxt, ctl->frame_no += hold;
        if (stepi % report == 0) {
            const double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            say("frame %lld: %d states kept of %d (%zu apart), best score %lld, %zu buckets, %.0f s", (long long)ctl->frame_no, n_nxt, n_c,
                order.size(), (long long)best, in_bucket.size(), el);
        }
    }
    stop_workers();
    g.m.unseen = false;
    if (found < 0) say("aktas: no state met the goal in %d frames: the best state's way is written", max_frames);
    std::vector<uint8_t> ans;
    {
        int at = 0;
        for (int s = int(hist.size()) - 1; s >= 0; s--) {
            const Link& l = hist[size_t(s)][size_t(at)];
            for (int h = 0; h < hold; h++) ans.push_back(l.pad);
            at = l.parent;
        }
        std::reverse(ans.begin(), ans.end());
    }
    g.restore(snap);
    g.m.pause_was = pause_was0;
    size_t used = ans.size();
    int end_wp = track(0, 0);
    for (size_t k = 0; k < ans.size(); k++) {
        step(g, ans[k]);
        end_wp = track(end_wp, int64_t(k) + 1);
        if (found >= 0 && eval(goal, ram, int64_t(k) + 1)) {
            used = k + 1;
            break;
        }
    }
    ans.resize(used);
    const bool ok = found < 0 || eval(goal, ram, int64_t(used)) != 0;
    write_file(out + "/best.movie", ans);
    g.save_state(out + "/best.state", &err);
    if (!prefix.empty() || !movie.empty()) {
        std::vector<uint8_t> whole;
        if (!prefix.empty() && !game::read_file(prefix, whole)) say("aktas: can't read the prefix %s", prefix.c_str());
        whole.insert(whole.end(), movie.begin(), movie.end());
        whole.insert(whole.end(), ans.begin(), ans.end());
        write_file(out + "/whole.movie", whole);
    }
    const double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    say("%llu states run, %.0f a second", (unsigned long long)expanded, double(expanded) / std::max(el, 1e-3));
    say("%s: %zu frames (%.2f s of the game), played again %s, score %lld; %.0f s of search", found >= 0 ? "GOAL" : "NO GOAL", ans.size(),
        double(ans.size()) / game::kFrameRate, ok ? "the goal holds" : "THE GOAL DOES NOT HOLD", (long long)eval(score, ram, int64_t(used)), el);
    if (log) fclose(log);
    return found >= 0 && ok ? 0 : 1;
}
