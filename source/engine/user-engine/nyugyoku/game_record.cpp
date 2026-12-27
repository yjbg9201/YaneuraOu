#include "../../../config.h"

#if defined(USER_ENGINE)

#include "game_record.h"

#include <chrono>
#include <cstdio>
#include <random>

namespace YaneuraOu::Nyugyoku {

const char* name(Source s) {
    switch (s)
    {
    case Source::Declare     : return "declare";
    case Source::Strict      : return "strict";
    case Source::Normal      : return "normal";
    case Source::SavedStrict : return "saved_strict";
    case Source::SavedNormal : return "saved_normal";
    default                  : return "engine";
    }
}

const char* name(Policy p) { return p == Policy::A ? "A" : "B"; }

namespace {

// JSONを組み立てる、最小限の道具
class Json {
   public:
    Json& text(const char* key, const std::string& value) {
        std::string s;
        for (const char c : value)
        {
            if (c == '"' || c == '\\')
                s += '\\';
            if (u8(c) < 0x20)
            {
                char hex[8];
                std::snprintf(hex, sizeof(hex), "\\u%04x", u8(c));
                s += hex;
            }
            else
                s += c;
        }
        return raw(key, '"' + s + '"');
    }
    Json& number(const char* key, u64 value) { return raw(key, std::to_string(value)); }
    Json& flag(const char* key, bool value) { return raw(key, value ? "true" : "false"); }
    Json& raw(const char* key, const std::string& value) {
        body += (body.empty() ? "" : ",") + ('"' + std::string(key) + "\":") + value;
        return *this;
    }
    std::string str() const { return '{' + body + '}'; }

   private:
    std::string body;
};

// 1つのモードの結果。調べていなければnull。
std::string report_json(const ModeReport& r) {
    if (!r.searched)
        return "null";
    Json j;
    j.text("result", r.verdict == Verdict::Proven ? "proven" : r.verdict == Verdict::Disproven ? "disproven" : "unknown");
    j.number("d", u64(r.d)).number("nodes", r.nodes).number("ms", r.milliseconds);
    if (r.verdict == Verdict::Proven)
        j.flag("filtered", r.filter != Filter::None);
    return j.str();
}

// エンジンが返した手と評価値。問い合わせていなければnull。
std::string evaluation_json(const std::optional<Evaluation>& e) {
    if (!e)
        return "null";
    return Json().text("move", e->move).raw("score", std::to_string(e->score)).flag("mate", e->mate).str();
}

}  // namespace

bool GameRecorder::open(const std::string& path) {
    if (path == openedPath)
        return true;
    finish("other");
    os.close();
    os.clear();
    openedPath.clear();
    if (path.empty())
        return true;
    os.open(path, std::ios::binary | std::ios::app);
    if (!os)
        return false;
    openedPath = path;
    return true;
}

void GameRecorder::write(const std::string& line) {
    if (!openedPath.empty())
        os << line + "\n" << std::flush;
}

void GameRecorder::new_game() {
    finish("other");
    moves = entered = lastPly = fell = returned = 0;
    wasNormal = owesReturn = false;
}

void GameRecorder::finish(const char* end) {
    if (finished)
        return;
    finished = true;
    write(Json()
            .text("type", "game")
            .text("game", gameId)
            .text("end", end)
            .text("policy", policy)
            .number("last_ply", u64(lastPly))
            .number("moves", u64(moves))
            .number("solver_moves", u64(entered))
            .number("fell_to_normal", u64(fell))
            .number("returned_to_strict", u64(returned))
            .str());
}

void GameRecorder::add(const MoveRecord& r) {
    if (finished)
    {
        // 対局の最初の手番。番号は、並行して動くほかのプロセスとも重ならないようにする。
        new_game();
        finished             = false;
        const auto        ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch());
        static const auto id = std::random_device{}() % 1000000;
        gameId               = std::to_string(ms.count()) + "-" + std::to_string(id) + "-" + std::to_string(++games);
        policy               = name(r.policy);
    }
    const Decision& d = r.decision;
    ++moves;
    entered += d.entered;
    lastPly = r.ply;

    // 「通常モードに落ちた」は、厳格モードで証明できず、通常モードで証明できた手番に入ったこと。
    // 方針Bでは採用しないが、同じように数える。続いている間は1回と数える。
    const bool strict = d.source == Source::Declare || d.source == Source::Strict || d.source == Source::SavedStrict;
    const bool normal = !strict
                     && (d.source == Source::Normal || d.source == Source::SavedNormal
                         || (d.normal.searched && d.normal.verdict == Verdict::Proven));
    fell += normal && !wasNormal;
    owesReturn |= normal;
    if (strict && owesReturn)
    {
        ++returned;
        owesReturn = false;
    }
    wasNormal = normal;

    Json j;
    j.text("type", "move").text("game", gameId).number("ply", u64(r.ply)).text("sfen", r.sfen);
    j.text("policy", name(r.policy)).flag("entry", d.entered);
    j.raw("strict", report_json(d.strict)).raw("normal", report_json(d.normal));
    j.text("move", r.move).text("source", r.source);
    if (d.source != Source::Engine)
        j.number("proof_d", u64(d.d));
    j.flag("mate", r.mate).number("budget_ms", r.budget).number("ms", r.milliseconds);
    if (d.conflict)
        j.flag("conflict", true);
    if (r.seek)
        j.raw("seek", Json().raw("usual", evaluation_json(r.seek->usual)).raw("wish", evaluation_json(r.seek->wish))
                            .raw("check", evaluation_json(r.seek->check)).str());
    write(j.str());

    if (d.source == Source::Declare)
        finish("declaration");
    else if (r.mate)
        finish("mate");
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
