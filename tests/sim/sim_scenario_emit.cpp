/** @file sim_scenario_emit.cpp
 *  @brief Scenario recording, telemetry, the issue ledger and repro shrinking.
 *  @ingroup Tests
 */

#include "sim_scenario_emit.h"
#include "game/server_turn_service.h"

#include "sim_driver.h"
#include "sim_probes.h"

namespace sim
{

QString Sim::scenarioZone(const QString &z)
{
    static const QMap<QString, QString> m = {{"table", "battlefield"}, {"grave", "graveyard"}, {"rfg", "exile"},
                                             {"hand", "hand"},         {"stack", "stack"},     {"command", "command"},
                                             {"deck", "library"}};
    return m.value(z);
}

QString Sim::refOf(int seat, const QString &zoneName, int cardId) const
{
    const Server_CardZone *z = seat >= 0 ? players[seat]->getZones().value(zoneName, nullptr) : nullptr;
    if (!z) {
        return {};
    }
    QString name;
    int nth = 0;
    for (const Server_Card *c : z->getCards()) {
        if (c->getId() == cardId) {
            nth = 0;
            name = c->getName();
            for (const Server_Card *d : z->getCards()) {
                if (d == c) {
                    break;
                }
                nth += d->getName() == name ? 1 : 0;
            }
            break;
        }
    }
    return name.isEmpty() ? QString() : (nth ? name + "#" + QString::number(nth + 1) : name);
}

QJsonObject Sim::snapshotStart(const QString &card) const
{
    static const QStringList basics = {"Plains", "Island", "Swamp", "Mountain", "Forest"};
    QSet<QString> names{card, "Grizzly Bears"};
    QJsonObject setup;
    setup["active"] = seatName(game->turn().getActivePlayer() >= 0 ? game->turn().getActivePlayer() : 0);
    setup["phase"] = "main1";
    for (int i = 0; i < 2; ++i) {
        QJsonObject mine;
        for (const char *zn : {ZoneNames::HAND, ZoneNames::TABLE, ZoneNames::GRAVE, ZoneNames::EXILE}) {
            const Server_CardZone *z = players[i]->getZones().value(zn, nullptr);
            QJsonArray list;
            for (const Server_Card *c : z ? z->getCards() : QList<Server_Card *>()) {
                if (ephemeral(c)) {
                    continue;
                }
                names.insert(c->getName());
                const bool ready =
                    QString(zn) == ZoneNames::TABLE && !c->getSummoningSick() && !basics.contains(c->getName());
                if (c->getTapped() || ready) {
                    QJsonObject o{{"name", c->getName()}};
                    if (c->getTapped()) {
                        o["tapped"] = true;
                    }
                    if (ready) {
                        o["ready"] = true;
                    }
                    list << o;
                } else {
                    list << c->getName();
                }
            }
            if (!list.isEmpty()) {
                mine[scenarioZone(zn)] = list;
            }
        }
        {
            // the top of the library decides what a reveal-until effect finds (Spellshift): keep its order
            const Server_CardZone *lib = players[i]->getZones().value(ZoneNames::DECK, nullptr);
            QJsonArray top;
            for (const Server_Card *c : lib ? lib->getCards().mid(0, 12) : QList<Server_Card *>()) {
                names.insert(c->getName());
                top << c->getName();
            }
            if (!top.isEmpty()) {
                mine["library_top"] = top;
            }
        }
        setup[seatName(i)] = mine;
    }
    QJsonArray cards;
    for (const QString &n : QStringList(names.begin(), names.end())) {
        cards << n;
    }
    return {{"cards", cards}, {"setup", setup}};
}

void Sim::recordStep(int seat, const GameCommand &c)
{
    const QString debug = QString::fromStdString(c.ShortDebugString());
    if (debug.contains("[Command_Query")) {
        return;
    }
    if (seat > 1) {
        result.probeTruncated = true;
        recordSteps = false;
        return;
    }
    const QString zoneTable = ZoneNames::TABLE;
    QJsonObject s;
    if (seat == 1) {
        s["by"] = "B";
    }
    auto skip = [&]() { result.probeSkipped << debug.section("]", 0, 0).mid(1) + ": " + debug.left(100); };
    auto seatOfPid = [&](int pid) { return seatByPlayerId(pid); };
    if (c.HasExtension(Command_MoveCard::ext)) {
        const auto &m = c.GetExtension(Command_MoveCard::ext);
        const QString from = QString::fromStdString(m.start_zone());
        const QString to = QString::fromStdString(m.target_zone());
        const int mine = players[seat]->getPlayerId();
        if (m.cards_to_move().card_size() != 1 || scenarioZone(from).isEmpty() || scenarioZone(to).isEmpty() ||
            m.target_player_id() != mine || m.start_player_id() != mine) {
            return skip();
        }
        const auto &item = m.cards_to_move().card(0);
        int fromId = item.card_id();
        if (from == ZoneNames::DECK) { // a hidden library names its cards by position
            const QList<Server_Card *> lib = zone(seat, ZoneNames::DECK)->getCards();
            fromId = fromId >= 0 && fromId < lib.size() ? lib.at(fromId)->getId() : -1;
        }
        const QString ref = refOf(seat, from, fromId);
        if (ref.isEmpty()) {
            return skip();
        }
        s["do"] = "move";
        s["card"] = ref;
        s["from"] = scenarioZone(from);
        s["to"] = scenarioZone(to);
        if (item.has_active_face()) {
            s["face"] = QString::fromStdString(item.active_face());
        }
        if (item.face_down()) {
            s["face_down"] = true;
        }
    } else if (c.HasExtension(Command_ResolveCard::ext)) {
        const int id = c.GetExtension(Command_ResolveCard::ext).card_id();
        const Server_Card *card = zone(seat, ZoneNames::STACK)->getCard(id);
        const QString ref = refOf(seat, ZoneNames::STACK, id);
        if (!card || ref.isEmpty()) {
            return skip();
        }
        if (card->isOfferedTrigger()) {
            s["do"] = "resolve_offer";
            s["source"] = card->getName();
        } else {
            s["do"] = "resolve";
            s["card"] = ref;
        }
    } else if (c.HasExtension(Command_UndoResolve::ext) || c.HasExtension(Command_UndoMana::ext)) {
        s["do"] = "undo";
        s["what"] = c.HasExtension(Command_UndoMana::ext) ? "mana" : "resolve";
    } else if (c.HasExtension(Command_RewindVote::ext)) {
        const auto v = c.GetExtension(Command_RewindVote::ext).vote();
        s["do"] = "vote";
        s["vote"] = v == Command_RewindVote::DENY ? "deny" : v == Command_RewindVote::WITHDRAW ? "withdraw" : "approve";
    } else if (c.HasExtension(Command_TapForMana::ext)) {
        const auto &t = c.GetExtension(Command_TapForMana::ext);
        const QString ref = refOf(seat, ZoneNames::TABLE, t.card_id());
        if (ref.isEmpty()) {
            return skip();
        }
        s["do"] = "tap_for_mana";
        s["card"] = ref;
        s["index"] = int(t.ability_index());
        QJsonArray choice;
        for (const auto &ch : t.choice()) {
            choice << QString::fromStdString(ch);
        }
        if (!choice.isEmpty()) {
            s["choice"] = choice;
        }
    } else if (c.HasExtension(Command_PayCost::ext)) {
        const auto &pc = c.GetExtension(Command_PayCost::ext);
        const QString from = pc.has_zone() ? QString::fromStdString(pc.zone()) : QString(ZoneNames::STACK);
        const QString ref = refOf(seat, from, pc.card_id());
        if (ref.isEmpty() || pc.sources_size() > 0 || pc.has_life() || pc.kicks() || pc.buyback() || pc.alt_cost() ||
            pc.force()) {
            return skip();
        }
        s["do"] = "pay_cost";
        s["card"] = ref;
        s["from"] = scenarioZone(from);
        if (pc.preview()) {
            s["preview"] = true;
        }
        if (pc.has_x()) {
            s["x"] = int(pc.x());
        }
        if (pc.has_payment()) {
            const auto &pay = pc.payment();
            QJsonObject o;
            const std::pair<const char *, int> amounts[] = {{"w", pay.w()}, {"u", pay.u()}, {"b", pay.b()},
                                                            {"r", pay.r()}, {"g", pay.g()}, {"c", pay.c()}};
            for (const auto &a : amounts) {
                if (a.second) {
                    o[a.first] = a.second;
                }
            }
            s["payment"] = o;
        }
    } else if (c.HasExtension(Command_ActivateAbility::ext)) {
        const auto &a = c.GetExtension(Command_ActivateAbility::ext);
        const QString ref = refOf(seat, ZoneNames::TABLE, a.card_id());
        if (ref.isEmpty() || a.unearth() || a.cast_prepared() || a.cycle()) {
            return skip();
        }
        s["do"] = "activate";
        s["card"] = ref;
        if (a.has_ability_key() && !a.ability_key().empty()) {
            // The key embeds card ids; name them so the scenario survives different ids.
            QStringList parts = QString::fromStdString(a.ability_key()).split(':');
            // Keys read "<kind>:<index>:<granting card id>:<name>:<api>"; only the id (third part) is a card.
            bool ok = false;
            if (parts.size() > 2 && parts[2].toInt(&ok) >= 0 && ok) {
                const QString idRef = refOf(seat, ZoneNames::TABLE, parts[2].toInt());
                parts[2] = idRef.isEmpty() ? parts[2] : "{id:" + idRef + "}";
            }
            s["key"] = parts.join(':');
        } else {
            s["index"] = int(a.ability_index());
        }
        if (a.pay_cost()) {
            s["pay_cost"] = true;
        }
        if (a.has_x()) {
            s["x"] = int(a.x());
        }
    } else if (c.HasExtension(Command_CreateArrow::ext)) {
        const auto &a = c.GetExtension(Command_CreateArrow::ext);
        const QString from = QString::fromStdString(a.start_zone());
        const QString ref = refOf(seat, from, a.start_card_id());
        const int targetSeat = seatOfPid(a.target_player_id());
        if (ref.isEmpty() || targetSeat < 0 || targetSeat > 1 || scenarioZone(from).isEmpty()) {
            return skip();
        }
        QJsonObject target{{"player", seatName(targetSeat)}};
        if (a.target_card_id() >= 0) {
            const QString tz = QString::fromStdString(a.target_zone());
            const QString tref = refOf(targetSeat, tz, a.target_card_id());
            if (tref.isEmpty() || scenarioZone(tz).isEmpty()) {
                return skip();
            }
            target["card"] = tref;
            target["zone"] = scenarioZone(tz);
        }
        s["do"] = "create_arrow";
        s["card"] = ref;
        s["from"] = scenarioZone(from);
        s["target"] = target;
    } else if (c.HasExtension(Command_SetCardCounter::ext)) {
        const auto &sc = c.GetExtension(Command_SetCardCounter::ext);
        const QString ref = refOf(seat, QString::fromStdString(sc.zone()), sc.card_id());
        if (ref.isEmpty() || !sc.has_counter_type() ||
            scenarioZone(QString::fromStdString(sc.zone())) != "battlefield") {
            return skip();
        }
        s["do"] = "set_counter";
        s["card"] = ref;
        s["counter"] = QString::fromStdString(sc.counter_type());
        s["value"] = int(sc.counter_value());
    } else if (c.HasExtension(Command_SetCardAttr::ext)) {
        const auto &sa = c.GetExtension(Command_SetCardAttr::ext);
        const QString ref = refOf(seat, QString::fromStdString(sa.zone()), sa.card_id());
        if (ref.isEmpty() || sa.attribute() != AttrTapped ||
            scenarioZone(QString::fromStdString(sa.zone())) != "battlefield") {
            return skip();
        }
        s["do"] = "set_attr";
        s["card"] = ref;
        s["attr"] = "tapped";
        s["value"] = QString::fromStdString(sa.attr_value());
    } else if (c.HasExtension(Command_SetActivePhase::ext)) {
        const int phase = int(c.GetExtension(Command_SetActivePhase::ext).phase());
        if (phase < 0 || phase > 10) {
            return skip();
        }
        s["do"] = "set_phase";
        s["phase"] = kPhaseNames[phase];
    } else if (c.HasExtension(Command_NextTurn::ext)) {
        s["do"] = "next_turn";
    } else if (c.HasExtension(Command_PromptResponse::ext)) {
        const auto &pr = c.GetExtension(Command_PromptResponse::ext);
        if (pr.amount_size() > 0 || pr.has_text()) {
            return skip();
        }
        s["do"] = "answer_prompt";
        QJsonArray options;
        for (const auto o : pr.option()) {
            options << int(o);
        }
        s["options"] = options;
        if (pr.cancel()) {
            s["cancel"] = true;
        }
    } else {
        return skip();
    }
    result.probeSteps << s;
}

QJsonObject telemetryOf(const Options &opt, const Result &r, const QString &tier)
{
    QJsonObject o;
    o["tier"] = tier;
    o["seed"] = QString::number(opt.seed);
    o["turns_requested"] = opt.turns;
    o["policy"] = opt.policy;
    o["probe_undo"] = opt.probeUndo;
    o["invariants"] = opt.invariants;
    o["result"] = r.error.isEmpty() ? "pass" : "fail";
    o["error"] = r.error.left(400);
    o["turns_played"] = r.turnsPlayed;
    o["spells_cast"] = r.spellsCast;
    o["attacks"] = r.attacks;
    o["wall_ms"] = double(r.wallMs);
    o["invariant_checks"] = r.invariantChecks;
    o["parity_checks"] = r.parityChecks;
    QJsonObject mana;
    mana["taps"] = r.manaTaps;
    mana["produced"] = r.manaProduced;
    mana["spent"] = r.manaSpent;
    mana["floating_lost"] = r.manaFloatingLost;
    mana["tap_refused"] = r.tapRefused;
    mana["pay_refused"] = r.payRefused;
    mana["refusals"] = QJsonArray::fromStringList(r.refusals);
    o["mana"] = mana;
    QJsonObject probe;
    probe["resolve"] = r.probesResolve;
    probe["combat_damage"] = r.probesCombatDamage;
    probe["attack"] = r.probesAttack;
    probe["mana"] = r.probesMana;
    probe["undo_refused"] = r.probeUndoRefused;
    probe["undo_partial"] = r.probeUndoPartial;
    probe["rewind_votes"] = r.probeRewindVotes;
    probe["prompt_undo_warnings"] = QJsonArray::fromStringList(r.promptUndoWarnings);
    probe["xfails"] = QJsonArray::fromStringList(r.xfails);
    o["probe"] = probe;
    o["adversarial_responses"] = r.cardsCastAdversarial;
    return o;
}

void emitTelemetry(const Options &opt, const Result &r, const QString &tier)
{
    const QByteArray line = QJsonDocument(telemetryOf(opt, r, tier)).toJson(QJsonDocument::Compact);
    std::cout << "[  TELEMETRY ] " << line.toStdString() << std::endl;
    if (!g_telemetry.isEmpty()) {
        QFile f(g_telemetry);
        if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
            f.write(line + "\n");
        }
    }
}

QString normalizeDetail(const QString &detail, const QString &card)
{
    QString d = detail;
    d.remove(QRegularExpression(
        "goo\\.gle/debug\\w*")); // protobuf DebugString markers (debugstr/debugonly) vary between builds
    d.replace(QRegularExpression(":\\s*[^:]*?#\\d+(?= in )"),
              ": <card>"); // "3 lifecycle hygiene: <any name>#12 in A's rfg"
    // any card being copied, not only the probed one
    d.replace(QRegularExpression("(?<=: )[^:]+(?= is leaving the battlefield)"), "<card>");
    d.replace(card, "<card>");
    d.replace("Grizzly Bears", "<card>");
    d.remove(QRegularExpression("#\\d+"));
    d.remove(QRegularExpression("\\d+"));
    return d.replace(QRegularExpression("\\s+"), " ").trimmed();
}

QString apiOf(const Options &opt, const Result &r)
{
    const int step = r.findingStep >= 0 ? r.findingStep : int(r.probeSteps.size()) - 1;
    if (step >= 0 && step < r.probeSteps.size() && r.probeSteps[step].contains("key")) {
        QString name = r.probeSteps[step]["key"].toString().section(':', -1);
        name.remove(QRegularExpression("^(AB|SP|DB)"));
        return name;
    }
    const QRegularExpressionMatch m = QRegularExpression("(?:^|\\n)\\s*(?:A:)?(?:SP|AB|DB)\\$\\s*(\\w+)")
                                          .match(readFile(opt.cards + "/" + scriptFile(opt.probeCard)));
    return m.hasMatch() ? m.captured(1) : QString("unknown");
}

Issue issueOf(const Options &opt, const Result &r)
{
    Issue is;
    is.cls = r.outcome;
    is.api = apiOf(opt, r);
    is.detail = normalizeDetail(r.outcomeDetail, opt.probeCard);
    // the raw detail is cut at 400 chars before normalizing, so its length varies with digits stripped: hash a fixed
    // prefix
    is.id = QString::fromLatin1(
        QCryptographicHash::hash((is.cls + "|" + is.api + "|" + is.detail.left(200)).toUtf8(), QCryptographicHash::Sha1)
            .toHex()
            .left(8));
    return is;
}

QJsonArray shapesOf(const QString &card)
{
    QJsonArray out;
    if (g_shapes.isEmpty()) {
        return out;
    }
    const QStringList lines = readFile(g_shapes).split('\n');
    for (int i = 1; i < lines.size() && out.size() < 8; ++i) {
        const QStringList cols = lines[i].trimmed().split('\t');
        if (cols.size() > 5) {
            for (const QString &sample : cols[5].split('|')) {
                if (sample.trimmed() == card) {
                    out << cols[0];
                    break;
                }
            }
        }
    }
    return out;
}

QString slug(const QString &s)
{
    QString out;
    for (const QChar c : s.toLower()) {
        out += c.isLetterOrNumber() ? c : QChar('-');
    }
    return out.replace(QRegularExpression("-+"), "-").remove(QRegularExpression("^-|-$"));
}

QString failureKey(const QJsonObject &scenario, const QString &card)
{
    static const QString dir =
        QDir::temp().filePath("sim_shrink_" + QString::number(QCoreApplication::applicationPid()));
    QDir().mkpath(dir);
    QFile f(dir + "/cand.json");
    if (!f.open(QIODevice::WriteOnly)) {
        return {};
    }
    QJsonObject o = scenario;
    o["xfail"] = "shrink"; // XFAIL reports the error; a pass is "remove xfail"
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
    f.close();
    QProcess p;
    p.start(g_scenarioRunner, {"--dir", dir, "--cards", g_cards});
    if (!p.waitForFinished(60000)) {
        p.kill();
        return {};
    }
    const QString out = QString::fromLocal8Bit(p.readAllStandardOutput());
    const QRegularExpressionMatch m = QRegularExpression("\\[  XFAIL   \\] [^:]*: step \\d+ (\\([^\\n]*)").match(out);
    return m.hasMatch() ? normalizeDetail(m.captured(1), card) : QString();
}

bool failureFitsFinding(const QString &key, const QString &cls, const QString &detail)
{
    if (cls.isEmpty()) {
        return true;
    }
    static const QRegularExpression runnerSide(
        QStringLiteral("^\\([a-z_]+\\): (no card |no offered trigger|no prompt is open|no snapshot|no mana source|no "
                       "target |no arrow target"
                       "|no attacker|no blocker|no source|bad zone|no Forge script|expected a prompt)"));
    if (runnerSide.match(key).hasMatch()) {
        return false;
    }
    if (key.contains("no resolved spell to undo") && !detail.contains("no resolved spell to undo")) {
        return false;
    }
    if (cls == "undo_mismatch") {
        return key.contains("state differs from snapshot");
    }
    if (cls.startsWith("invariant:")) {
        return key.contains("invariant ") || key.contains("snapshot is not reproducible") || key.contains("reconnect");
    }
    if (cls == "support_mismatch") {
        // a refusal must give the finding's reason: the text after "code N" (digits are already stripped from both)
        for (const QString &lead : {QStringLiteral("command refused: code"),
                                    QStringLiteral("the command was accepted but refused to resolve: ")}) {
            const int at = key.indexOf(lead);
            if (at >= 0) {
                static const QRegularExpression codeDigits(QStringLiteral("^\\d*\\s*"));
                QString reason = key.mid(at + lead.size()).simplified();
                reason.remove(
                    codeDigits); // "command refused: code 3 <reason>" (the key is trimmed, so it may end at "code")
                reason = reason.left(30);
                // a refused tap's notice reason is not in the finding's text: the tap is the finding's own step
                if (detail.contains("MANA_REFUSED")) {
                    return key.startsWith("(tap_for_mana):");
                }
                // an empty reason (a trimmed key) fits only the payment of an unpaid finding
                if (reason.isEmpty()) {
                    return detail.startsWith("unpaid") && key.startsWith("(pay_cost):");
                }
                return detail.contains(reason);
            }
        }
        return key.contains("tapped") || key.contains("expected");
    }
    return true;
}

bool stepMakesState(const QString &verb)
{
    return verb == "resolve" || verb == "resolve_offer" || verb == "activate" || verb == "declare_attacker" ||
           verb == "confirm_combat" || verb == "deal_combat_damage";
}

QJsonObject sizesOf(const QJsonObject &o)
{
    int entries = 0;
    for (const QString &seat : {"A", "B"}) {
        const QJsonObject zones = o["setup"].toObject()[seat].toObject();
        for (auto it = zones.begin(); it != zones.end(); ++it) {
            entries += it.value().toArray().size();
        }
    }
    return {{"cards", o["cards"].toArray().size()}, {"setup", entries}, {"steps", o["steps"].toArray().size()}};
}

bool shrinkScenario(QJsonObject &o,
                    const QString &card,
                    int cap,
                    int *attempts,
                    const QString &cls,
                    const QString &detail,
                    QString *firstFailure)
{
    const QString want = failureKey(o, card);
    *attempts = 1;
    if (firstFailure) {
        *firstFailure = want;
    }
    if (want.isEmpty() || !failureFitsFinding(want, cls, detail)) {
        return false;
    }
    // The steps a finding is about stay: an undo takes back a resolve, a resolve_offer answers what a resolve, an
    // activation or an attack put there. Dropping one leaves a scenario that fails for another reason (the same error
    // text, or none to compare).
    bool dependsOnSteps = false;
    for (const QJsonValue &v : o["steps"].toArray()) {
        const QString verb = v.toObject()["do"].toString();
        dependsOnSteps = dependsOnSteps || verb == "undo" || verb == "resolve_offer";
    }
    const QJsonObject before = sizesOf(o);
    bool changed = true;
    while (changed && *attempts < cap) {
        changed = false;
        // setup entries
        for (const QString &seat : {"B", "A"}) {
            QJsonObject setup = o["setup"].toObject();
            QJsonObject zones = setup[seat].toObject();
            for (const QString &zone : zones.keys()) {
                for (int i = zones[zone].toArray().size() - 1; i >= 0 && *attempts < cap; --i) {
                    QJsonArray arr = zones[zone].toArray();
                    const QJsonValue v = arr[i];
                    if (zone == "library_top") {
                        continue; // the library order is what a reveal-until effect finds
                    }
                    if (zone == "hand" && (v.isString() ? v.toString() : v.toObject()["name"].toString()) == card) {
                        continue; // the card under test
                    }
                    // Mana sources stay: without them a payment step "reproduces" a refusal that is only the missing
                    // lands.
                    const QString entry = v.isString() ? v.toString() : v.toObject()["name"].toString();
                    if (zone == "battlefield" &&
                        QStringList{"Plains", "Island", "Swamp", "Mountain", "Forest"}.contains(entry)) {
                        continue;
                    }
                    arr.removeAt(i);
                    QJsonObject z2 = zones;
                    z2[zone] = arr;
                    QJsonObject s2 = setup;
                    s2[seat] = z2;
                    QJsonObject cand = o;
                    cand["setup"] = s2;
                    ++*attempts;
                    if (failureKey(cand, card) == want) {
                        o = cand;
                        setup = s2;
                        zones = z2;
                        changed = true;
                    }
                }
            }
        }
        // steps
        for (int i = o["steps"].toArray().size() - 1; i >= 0 && *attempts < cap; --i) {
            QJsonArray steps = o["steps"].toArray();
            const QString verb = steps[i].toObject()["do"].toString();
            if (verb == "tap_for_mana" || verb == "pay_cost" || verb == "set_counter" || verb == "create_arrow" ||
                (verb == "undo" && steps[i].toObject()["what"].toString() == "mana")) {
                continue; // the payment and the counters the probe set are part of the state, not noise
            }
            if (steps[i].toObject().contains("expect") || verb == "snapshot" || verb == "assert_reconnect_parity") {
                continue; // what the scenario checks, and the snapshot a check compares with
            }
            if (dependsOnSteps && stepMakesState(verb)) {
                continue; // the resolve, activation or attack an undo or resolve_offer depends on
            }
            steps.removeAt(i);
            QJsonObject cand = o;
            cand["steps"] = steps;
            ++*attempts;
            if (failureKey(cand, card) == want) {
                o = cand;
                changed = true;
            }
        }
    }
    // card names no setup entry or step mentions any more
    const QString text = QString::fromUtf8(
        QJsonDocument(QJsonObject{{"setup", o["setup"]}, {"steps", o["steps"]}}).toJson(QJsonDocument::Compact));
    QJsonArray cards;
    for (const QJsonValue &c : o["cards"].toArray()) {
        if (c.isString() ? text.contains("\"" + c.toString() + "\"") || text.contains("\"" + c.toString() + "#")
                         : true) {
            cards << c;
        }
    }
    if (cards.size() < o["cards"].toArray().size() && *attempts < cap) {
        QJsonObject cand = o;
        cand["cards"] = cards;
        ++*attempts;
        if (failureKey(cand, card) == want) {
            o = cand;
        }
    }
    o["shrunk_from"] = before;
    return true;
}

QString emitScenario(const Options &opt,
                     const Result &r,
                     const QString &policy,
                     const Issue &is,
                     const QString &dir,
                     QString *why)
{
    const QDir d(dir);
    const QStringList existing = d.entryList({"*-" + is.id + ".json"});
    if (!existing.isEmpty()) {
        return d.filePath(existing.first());
    }
    QList<QJsonObject> steps = r.probeSteps;
    if (steps.isEmpty() || r.probeStart.isEmpty()) {
        *why = "no steps recorded";
        return {};
    }
    const QString cls = r.outcome;
    if (cls == "support_mismatch") {
        const int at = qBound(0, r.findingStep, int(steps.size()) - 1);
        steps = steps.mid(0, at + 1);
        QJsonObject expect;
        expect["accepted"] = true; // not refused, and no RESOLVE_REFUSED notice
        if (r.outcomeDetail.contains("{T} was not paid")) {
            expect["cards"] = QJsonArray{
                QJsonObject{{"name", steps[at]["card"].toString()}, {"zone", "battlefield"}, {"tapped", true}}};
        }
        steps[at]["expect"] = expect;
    } else if (cls == "invariant:2" || cls == "invariant:3") {
        steps.last()["expect"] = QJsonObject{{"invariants", true}};
    } else if (cls == "invariant:4") {
        steps << QJsonObject{{"do", "assert_reconnect_parity"}};
    } else if (cls == "undo_mismatch") {
        // Snapshot before each undone step; each undo must bring that state back.
        int snap = 0;
        for (int i = 0; i < steps.size(); ++i) {
            if (steps[i]["do"].toString() != "undo") {
                continue;
            }
            const bool mana = steps[i]["what"].toString() == "mana";
            int j = i - 1;
            while (j >= 0 && !(mana ? steps[j]["do"].toString() == "tap_for_mana"
                                    : steps[j]["do"].toString().startsWith("resolve"))) {
                --j;
            }
            if (j < 0) {
                continue;
            }
            const QString name = "before-" + QString::number(++snap);
            steps[i]["expect"] = QJsonObject{{"matches_snapshot", name}};
            steps.insert(j, QJsonObject{{"do", "snapshot"}, {"name", name}});
            ++i;
        }
    } else {
        *why = "class " + cls + " has no scenario form";
        return {};
    }
    QJsonArray stepArray;
    for (const QJsonObject &s : steps) {
        stepArray << s;
    }
    const QString name = slug(opt.probeCard) + "-" + slug(cls) + "-" + is.id;
    QJsonObject o;
    o["name"] = name;
    o["origin"] = QString("found by sim_runner --probe-card \"%1\" --policy %2 --seed %3%4: %5 (%6)")
                      .arg(opt.probeCard, policy, QString::number(opt.seed),
                           opt.probeLore ? QString(" --probe-lore %1").arg(opt.probeLore) : QString(), cls,
                           r.outcomeDetail.left(160));
    o["xfail"] = is.id + " " + cls + " (" + opt.probeCard + "): " + r.outcomeDetail.simplified().left(150);
    o["cards"] = r.probeStart["cards"];
    o["setup"] = r.probeStart["setup"];
    o["steps"] = stepArray;
    {
        // scenario_runner loads only the token scripts a scenario lists; take them from the probed card's script
        QStringList tokens;
        const QString text = readFile(opt.cards + "/" + scriptFile(opt.probeCard));
        QRegularExpressionMatchIterator it = QRegularExpression("TokenScript\\$\\s*([A-Za-z0-9_,]+)").globalMatch(text);
        while (it.hasNext()) {
            for (const QString &t : it.next().captured(1).split(',', Qt::SkipEmptyParts)) {
                if (!tokens.contains(t)) {
                    tokens << t;
                }
            }
        }
        if (!tokens.isEmpty()) {
            o["tokens"] = QJsonArray::fromStringList(tokens);
        }
    }
    if (!r.probeSkipped.isEmpty()) {
        o["skipped_commands"] = QJsonArray::fromStringList(r.probeSkipped);
    }
    const QString detail = normalizeDetail(r.outcomeDetail, opt.probeCard);
    QString firstFailure;
    if (!g_noShrink) {
        int attempts = 0;
        if (!shrinkScenario(o, opt.probeCard, 200, &attempts, cls, detail, &firstFailure)) {
            *why = firstFailure.isEmpty()
                       ? "the emitted scenario does not reproduce under scenario_runner (" + g_scenarioRunner + ")"
                       : "the emitted scenario fails for another reason than the finding: " + firstFailure.left(160);
            return {};
        }
        std::cerr << "shrunk " << name.toStdString() << " in " << attempts << " runs" << std::endl;
    } else {
        firstFailure = failureKey(o, opt.probeCard);
        if (firstFailure.isEmpty() || !failureFitsFinding(firstFailure, cls, detail)) {
            *why = "the emitted scenario does not reproduce the finding (" + firstFailure.left(160) + ")";
            return {};
        }
    }
    QDir().mkpath(dir);
    const QString path = d.filePath(name + ".json");
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        *why = "cannot write " + path;
        return {};
    }
    f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    return path;
}

QString repoRelative(const QString &path)
{
    const QDir root(QFileInfo(g_ledger).absoluteDir().absoluteFilePath("../.."));
    const QString rel = root.relativeFilePath(QFileInfo(path).absoluteFilePath());
    return rel.startsWith("..") ? path : rel;
}

void updateLedger(const Options &opt, const Issue &is, const QString &policy, const QString &scenarioPath)
{
    QList<QJsonObject> entries;
    for (const QString &line : readFile(g_ledger).split('\n', Qt::SkipEmptyParts)) {
        entries << QJsonDocument::fromJson(line.toUtf8()).object();
    }
    const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    QJsonObject *e = nullptr;
    for (QJsonObject &x : entries) {
        if (x["id"].toString() == is.id) {
            e = &x;
        }
    }
    if (!e) {
        entries << QJsonObject{{"id", is.id},         {"class", is.cls}, {"api", is.api},
                               {"detail", is.detail}, {"count", 0},      {"first_seen", now}};
        e = &entries.last();
    }
    (*e)["count"] = (*e)["count"].toInt() + 1;
    (*e)["last_seen"] = now;
    QJsonArray cards = (*e)["cards"].toArray();
    bool known = false;
    for (const QJsonValue &c : cards) {
        known = known || c.toString() == opt.probeCard;
    }
    if (!known && cards.size() < 5) {
        cards << opt.probeCard;
    }
    (*e)["cards"] = cards;
    QJsonArray shapes = (*e)["shapes"].toArray();
    for (const QJsonValue &k : shapesOf(opt.probeCard)) {
        bool have = false;
        for (const QJsonValue &h : shapes) {
            have = have || h == k;
        }
        if (!have && shapes.size() < 12) {
            shapes << k;
        }
    }
    (*e)["shapes"] = shapes;
    if (!e->contains("repro")) {
        (*e)["repro"] = QString("sim_runner --probe-card \"%1\" --policy %2 --seed %3%4")
                            .arg(opt.probeCard, policy, QString::number(opt.seed),
                                 opt.probeLore ? QString(" --probe-lore %1").arg(opt.probeLore) : QString());
    }
    if (!scenarioPath.isEmpty() && (*e)["scenario"].toString().isEmpty()) {
        (*e)["scenario"] = repoRelative(scenarioPath);
    } else if (QFileInfo((*e)["scenario"].toString()).isAbsolute()) {
        (*e)["scenario"] = repoRelative((*e)["scenario"].toString());
    }
    QFile f(g_ledger);
    if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        for (const QJsonObject &x : entries) {
            f.write(QJsonDocument(x).toJson(QJsonDocument::Compact) + "\n");
        }
    }
}

void emitProbe(const Options &opt, const Result &r, const QString &policy, const QJsonObject &extra)
{
    QJsonObject o = extra;
    o["card"] = opt.probeCard;
    o["policy"] = policy;
    o["seed"] = QString::number(opt.seed);
    o["lore"] = opt.probeLore;
    o["outcome"] = r.outcome;
    o["detail"] = r.outcomeDetail;
    o["rewind_votes"] = r.probeRewindVotes;
    o["commands"] = QJsonArray::fromStringList(r.probeCommands);
    o["triggers_fired"] = QJsonArray::fromStringList(r.triggersFired);
    o["triggers_silent"] = QJsonArray::fromStringList(r.triggersSilent);
    o["triggers_unexercised"] = QJsonArray::fromStringList(r.triggersUnexercised);
    const QByteArray line = QJsonDocument(o).toJson(QJsonDocument::Compact);
    std::cout << line.toStdString() << std::endl;
    if (!g_telemetry.isEmpty()) {
        QFile f(g_telemetry);
        if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
            f.write(line + "\n");
        }
    }
}

} // namespace sim
