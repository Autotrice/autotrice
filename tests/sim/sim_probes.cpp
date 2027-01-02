/** @file sim_probes.cpp
 *  @brief class Sim: undo/redo probes and the single-card probe; which refusals are expected.
 *  @ingroup Tests
 */

#include "sim_probes.h"
#include "game/server_turn_service.h"

#include "sim_driver.h"
#include "sim_scenario_emit.h"

namespace sim
{

int findingStepFor(const QList<QJsonObject> &steps, const QString &detail)
{
    int step = int(steps.size()) - 1;
    if (detail.startsWith("RESOLVE_REFUSED")) { // noted after the fact: the step is the last resolve
        while (step > 0 && !steps[step]["do"].toString().startsWith("resolve")) {
            --step;
        }
    } else if (detail.contains("MANA_REFUSED")) { // the refused tap is the finding: the scenario ends there
        for (int i = step; i >= 0; --i) {
            if (steps[i]["do"].toString() == "tap_for_mana") {
                return i;
            }
        }
    } else if (detail.startsWith("unpaid")) { // cast() undoes the mana after the refusal: the step is the payment
        for (int i = step; i >= 0; --i) {
            if (steps[i]["do"].toString() == "pay_cost") {
                return i;
            }
        }
    }
    return step;
}

bool refusedUndoIsPartialRewind(int recordsUndone)
{
    return recordsUndone >= 2;
}

bool refusalIsByTheRules(const QString &detail, bool arrowFromServerList)
{
    // The probe drew the arrow from the server's own legal-target list: "is not a legal target" then means two server
    // checks disagree, which is a real gap.
    if (arrowFromServerList && detail.contains(QLatin1String("is not a legal target"), Qt::CaseInsensitive)) {
        return false;
    }
    static const QRegularExpression byTheRules(
        QStringLiteral(
            // a cost that cannot be paid: nothing to discard, sacrifice, reveal or tap
            "isn't there to pay with"
            // a forbidden timing
            "|can't be cast in this phase|forbids casting|can only be cast (in its owner's main phase|during)"
            "|can only be activated as a sorcery|can only (?:\\w+ )?(?:before or )?during combat|can only tap for mana "
            "in your main phase"
            "|cast it only during|can only boast if|can only be activated in a Commander game|already used "
            "that|already used a loyalty"
            "|can only activate this ability (?:once|\\d+ time)|can't be activated: .* forbids it"
            // an activation or cast condition that is not met
            "|can only be activated if |its condition is not met"
            // an ability that works only from another zone
            "|can only be activated from |it is cast only from the graveyard|can't be cast from the graveyard"
            // illegal or missing targets
            "|is not a legal target|no legal target for|not enough legal targets|can't be targeted: .* forbids it"
            "|targets must have different controllers|the targets have different controllers|they have different "
            "controllers"
            "|this Aura needs a target|targets share only|no legal choice of modes"),
        QRegularExpression::CaseInsensitiveOption);
    return byTheRules.match(detail).hasMatch();
}

QString firstProbeRefusal(const QStringList &commands, bool arrowFromServerList)
{
    static const QRegularExpression refusedLine(QStringLiteral("\\[refused: (.*)\\] -> code \\d+$|-> code 11$"));
    static const QRegularExpression promptIdRe(
        QStringLiteral("\\[Command_PromptResponse\\.ext\\] \\{[^}]*\\bprompt_id: (\\d+)\\b"));
    static const QRegularExpression cancelTrueRe(
        QStringLiteral("\\[Command_PromptResponse\\.ext\\] \\{[^}\"]*\\bcancel: true\\b"));
    for (int i = 0; i < commands.size(); ++i) {
        const QString &line = commands[i];
        const QRegularExpressionMatch m = refusedLine.match(line);
        if (!m.hasMatch()) {
            continue;
        }
        const QString reason = m.captured(1);
        if (reason.isEmpty() && line.contains(QLatin1String("[Command_UndoResolve.ext]"))) {
            continue;
        }
        if (reason.isEmpty()) {
            const QRegularExpressionMatch pm = promptIdRe.match(line);
            if (pm.hasMatch()) {
                const QString promptId = pm.captured(1);
                bool retriedOk = false;
                for (int j = i + 1; j < commands.size(); ++j) {
                    const QString &next = commands[j];
                    const QRegularExpressionMatch nm = promptIdRe.match(next);
                    if (!nm.hasMatch() || nm.captured(1) != promptId) {
                        break;
                    }
                    if (!refusedLine.match(next).hasMatch() && next.endsWith(QLatin1String(" -> code 1"))) {
                        retriedOk = !cancelTrueRe.match(next).hasMatch();
                        break;
                    }
                }
                if (retriedOk) {
                    continue;
                }
            }
        }
        if (reason.contains(QLatin1String("draw an arrow"), Qt::CaseInsensitive)) {
            const int noteAt = line.indexOf(QLatin1String("  # resolve "));
            const int refAt = line.indexOf(QLatin1String("  [refused: "), noteAt);
            if (noteAt >= 0 && refAt > noteAt) {
                const QString subject = line.mid(noteAt + 12, refAt - (noteAt + 12));
                const QString retryTag = QStringLiteral("  # resolve ") + subject + QStringLiteral(" (arrow drawn)");
                bool retried = false;
                for (int j = i + 1; j < commands.size(); ++j) {
                    const QString &next = commands[j];
                    if (next.contains(retryTag + QLatin1String(" -> code ")) ||
                        next.contains(retryTag + QLatin1String("  [refused: "))) {
                        retried = true;
                        break;
                    }
                    if (!next.contains(QLatin1String("  # query targets of the stack object")) &&
                        !next.contains(QLatin1String("  # arrow for the stack object"))) {
                        break;
                    }
                }
                if (retried) {
                    continue;
                }
            }
        }
        if (!refusalIsByTheRules(reason, arrowFromServerList)) {
            return line.left(400);
        }
    }
    return {};
}

Sim::PickedOption Sim::pickedOption(const ServerInfo_Prompt::Option &option)
{
    return {QString::fromStdString(option.label()), int(option.player_id()), QString::fromStdString(option.zone_name()),
            int(option.card_id())};
}

bool Sim::sampleProbe()
{
    return opt.probeUndo && !failed && !probesDisabled && int(probeRng.rand(0, 99)) < opt.probeRate;
}

QStringList Sim::flatten(const QString &prefix, const QString &text)
{
    QStringList out;
    QStringList path;
    for (const QString &raw : text.split('\n', Qt::SkipEmptyParts)) {
        const QString l = raw.trimmed();
        if (l.endsWith('{')) {
            path << l.left(l.size() - 1).trimmed();
        } else if (l == "}") {
            if (!path.isEmpty()) {
                path.removeLast();
            }
        } else {
            out << prefix + path.join('.') + (path.isEmpty() ? "" : " ") + l;
        }
    }
    return out;
}

Sim::Dump Sim::dumpState() const
{
    Dump d;
    QSet<int> tokIds;
    int tokenSeq = 0;
    for (int p = 0; p < SEATS; ++p) {
        if (players[p]->getConceded()) {
            d.lines << QString("%1: conceded").arg(seatName(p));
            continue;
        }
        // Reads only, so a player's cards share one evaluation. It ends before the snapshot below, which has its own.
        const serverrules::BoardEvalScope evalScope(game, server.library);
        for (auto it = players[p]->getZones().constBegin(); it != players[p]->getZones().constEnd(); ++it) {
            for (const Server_Card *card : it.value()->getCards()) {
                ServerInfo_Card info;
                const_cast<Server_Card *>(card)->getInfo(&info);
                const QString zname = it.value()->getName();
                if (zname == ZoneNames::DECK) {
                    d.order << QString("%1.deck#%2 at %3,%4")
                                   .arg(seatName(p))
                                   .arg(card->getId())
                                   .arg(info.x())
                                   .arg(info.y());
                    info.clear_x();
                    info.clear_y();
                }
                QString label = QString::number(card->getId());
                if (!info.ability_token() && !info.token_script().empty()) {
                    // A token a resolve created gets a fresh, never reused id when the resolve is redone: compare by
                    // position
                    label = QString("token%1").arg(tokenSeq++);
                    info.clear_id();
                }
                d.lines << QString("%1.%2#%3 %4")
                               .arg(seatName(p), zname, label, QString::fromStdString(info.ShortDebugString()));
                if (info.ability_token()) {
                    tokIds.insert(card->getId());
                    label = QString("tok%1.%2").arg(info.ability_source_id()).arg(info.ability_index());
                    info.clear_id();
                }
                d.triggerLines << QString("%1.%2#%3 %4")
                                      .arg(seatName(p), zname, label, QString::fromStdString(info.ShortDebugString()));
            }
        }
        for (auto *counter : players[p]->getCounters()) {
            d.lines << QString("%1.counter#%2 = %3").arg(seatName(p)).arg(counter->getId()).arg(counter->getCount());
            d.triggerLines << d.lines.last();
        }
    }
    Event_GameStateChanged snap = SimGameAccess::snapshot(game, players[viewerSeat()], true);
    for (ServerInfo_Player &sp : *snap.mutable_player_list()) {
        sp.clear_zone_list();
        const QStringList f =
            flatten(QString("player %1 ").arg(sp.properties().player_id()), QString::fromStdString(sp.DebugString()));
        d.lines << f;
        d.triggerLines << f;
    }
    for (const ServerInfo_ResolveHistoryEntry &e : snap.resolve_history()) {
        d.history.append(
            {int(e.id()), e.is_step(),
             e.kind() != ServerInfo_ResolveHistoryEntry::ACTION && e.kind() != ServerInfo_ResolveHistoryEntry::STEP,
             QString::fromStdString(e.label())});
    }
    snap.clear_player_list();
    snap.clear_seconds_elapsed();
    snap.clear_local_player_id();
    for (const QString &t : flatten("game ", QString::fromStdString(snap.DebugString()))) {
        d.lines << t;
        const int at = t.indexOf("card_id: ");
        if (at < 0 || !tokIds.contains(t.mid(at + 9).toInt())) {
            d.triggerLines << t;
        }
    }
    return d;
}

QString Sim::diffLines(const QStringList &before, const QStringList &after)
{
    QMap<QString, int> balance;
    for (const QString &l : before) {
        ++balance[l];
    }
    for (const QString &l : after) {
        --balance[l];
    }
    QStringList out;
    int shown = 0;
    for (auto it = balance.constBegin(); it != balance.constEnd(); ++it) {
        if (it.value() != 0 && shown++ < 16) {
            out << QString("  %1 %2").arg(it.value() > 0 ? "- (lost)" : "+ (extra)", it.key());
        }
    }
    return out.join("\n");
}

Sim::Dump Sim::withResolveIdsByPosition(Dump d)
{
    static const QRegularExpression idField(QStringLiteral("^(game resolve_history .*?)id: \\d+(.*)$"));
    int seen = 0;
    for (QString &line : d.lines) {
        const QRegularExpressionMatch m = idField.match(line);
        if (m.hasMatch()) {
            line = m.captured(1) + QStringLiteral("id: #%1").arg(seen++) + m.captured(2);
        }
    }
    return d;
}

QString Sim::stripCardIds(QString l)
{
    static const QRegularExpression label(QStringLiteral("#\\d+"));
    static const QRegularExpression field(QStringLiteral(
        "\\b(id|card_id|start_card_id|attach_card_id|ability_source_id|source_id|target_card_id): \\d+"));
    l.replace(label, QStringLiteral("#"));
    l.replace(field, QStringLiteral("\\1: "));
    return l;
}

Sim::Dump Sim::withoutPushedOutResolve(const Dump &pre, const Dump &post, const Dump &got)
{
    constexpr int limit = 50; // Server_Game::MAX_UNDO_ENTRIES, steps not counted
    const QLatin1String lastResolve("game last_resolve_");
    const auto last =
        std::find_if(pre.history.crbegin(), pre.history.crend(), [](const HistoryEntry &e) { return e.resolve; });
    if (last == pre.history.crend() || post.history.isEmpty() || got.history.isEmpty()) {
        return pre;
    }
    const auto actions =
        std::count_if(post.history.cbegin(), post.history.cend(), [](const HistoryEntry &e) { return !e.step; });
    const auto newer = [&last](const HistoryEntry &e) { return e.id > last->id; };
    const bool pushedOut = actions == limit && std::all_of(post.history.cbegin(), post.history.cend(), newer) &&
                           std::all_of(got.history.cbegin(), got.history.cend(), newer);
    const bool namesOne = std::any_of(got.lines.cbegin(), got.lines.cend(),
                                      [&lastResolve](const QString &l) { return l.startsWith(lastResolve); });
    if (!pushedOut || namesOne) {
        return pre;
    }
    commandLog << QString("PROBE NOTE the full history (%1 actions) pushed out the last resolve %2 (id %3, oldest "
                          "left is id %4): not expected back")
                      .arg(actions)
                      .arg(last->label)
                      .arg(last->id)
                      .arg(post.history.first().id);
    std::cerr << commandLog.last().toStdString() << std::endl; // a run that passes writes no command file
    Dump out = pre;
    for (QStringList *lines : {&out.lines, &out.triggerLines}) {
        lines->erase(std::remove_if(lines->begin(), lines->end(),
                                    [&lastResolve](const QString &l) { return l.startsWith(lastResolve); }),
                     lines->end());
    }
    return out;
}

QString Sim::compareDumps(const Dump &want, const Dump &got, bool compareOrder) const
{
    // A history at its cap (Server_Game::MAX_UNDO_ENTRIES, 50 non-step entries) drops its oldest entry when the probed
    // resolve pushes a new one, and no undo can bring that back: a long probe run is always there, so the history
    // lines carry no signal then (found by the attack sweep: "undo drops the first resolve_history record").
    const auto historyActions = [](const Dump &d) {
        int n = 0;
        for (const QString &l : d.lines) {
            n += l == QLatin1String("game resolve_history is_step: false") ? 1 : 0;
        }
        return n;
    };
    // The cap is reached when the probed command pushes the history past 50 between the two dumps, not only when the
    // earlier dump was already full: an undo of a resolve that pushed 2 records onto 49 cannot bring back the evicted
    // one.
    if (historyActions(want) >= 50 || historyActions(want) + newHistoryRecords > 50) {
        const auto noHistory = [](const QStringList &in) {
            QStringList out;
            for (const QString &l : in) {
                if (!l.startsWith(QLatin1String("game resolve_history "))) {
                    out << l;
                }
            }
            return out;
        };
        Dump a = want, b = got;
        a.lines = noHistory(want.lines);
        b.lines = noHistory(got.lines);
        a.triggerLines = noHistory(want.triggerLines);
        b.triggerLines = noHistory(got.triggerLines);
        return compareDumpsExact(a, b, compareOrder);
    }
    return compareDumpsExact(want, got, compareOrder);
}

QString Sim::compareDumpsExact(const Dump &want, const Dump &got, bool compareOrder) const
{
    QString diff = diffLines(want.lines, got.lines);
    lastTriggerIdOnly = lastPtOnly = false;
    if (!diff.isEmpty() && !(compareOrder && want.order != got.order)) {
        lastTriggerIdOnly = diffLines(want.triggerLines, got.triggerLines).isEmpty();
        static const QRegularExpression pt(" pt: \"[^\"]*\"");
        QStringList a = want.lines, b = got.lines;
        for (QString &l : a) {
            l.remove(pt);
        }
        for (QString &l : b) {
            l.remove(pt);
        }
        lastPtOnly = diffLines(a, b).isEmpty();
    }
    if (compareOrder && want.order != got.order) {
        diff += (diff.isEmpty() ? "" : "\n") + QString("  library order differs");
    }
    lastIdOnly = false;
    if (!diff.isEmpty()) {
        // The server legitimately issues a new id to a created copy or token and to a card that changes owner or
        // goes face down (server_abstract_player.cpp moveCard / newCardId): compare by name, zone and state.
        QStringList a, b, oa, ob;
        for (const QString &l : want.lines) {
            a << stripCardIds(l);
        }
        for (const QString &l : got.lines) {
            b << stripCardIds(l);
        }
        for (const QString &l : want.order) {
            oa << stripCardIds(l);
        }
        for (const QString &l : got.order) {
            ob << stripCardIds(l);
        }
        lastIdOnly = diffLines(a, b).isEmpty() && (!compareOrder || oa == ob);
    }
    return diff;
}

const QList<Sim::Xfail> &Sim::knownXfails()
{
    static const QList<Xfail> list = {
        {"refused-undo-changed-state", "", 2,
         "XFAIL refused-undo-combat-pt: a refused undo after combat damage leaves a creature's pt changed (3/1 became "
         "1/1)",
         false},
    };
    return list;
}

void Sim::noteXfailOnce(const QString &key, const QString &note)
{
    const QString line = key + " -- " + note;
    if (!result.xfails.contains(line)) {
        result.xfails << line;
    }
}

void Sim::reportProbe(const QString &kind, const QString &subject, const QString &diff, bool soft)
{
    const QString key = kind + ":" + subject;
    const QString text = QString("%1 of %2 did not restore the state:\n%3").arg(kind, subject, diff);
    commandLog << "PROBE MISMATCH " + text;
    if (soft) {
        result.promptUndoWarnings << key;
        return;
    }
    for (const Xfail &x : knownXfails()) {
        const bool match = x.shape == 1   ? lastTriggerIdOnly
                           : x.shape == 2 ? lastPtOnly
                                          : diff.contains(QString::fromLatin1(x.contains));
        if (kind == QString::fromLatin1(x.kind) && match) {
            noteXfailOnce(kind + ":" + QString::fromLatin1(x.note).section(' ', 1, 1), QString::fromLatin1(x.note));
            if (!x.keepProbing) {
                probesDisabled = true; // the state may have diverged from a clean run
            }
            return;
        }
    }
    if (attackSoft) {
        // The attack part of a card probe: a mismatch is recorded as the card's finding (first one wins, so "attack
        // trigger not offered" is not hidden by a later undo mismatch) and the probe plays on without more undo probes.
        probeFinding("undo_mismatch", "5 undo probe: " + text);
        probesDisabled = true;
        return;
    }
    fail("5 undo probe", text);
}

void Sim::probeResolve(int seat,
                       const GameCommand &command,
                       const QString &subject,
                       const Dump &pre,
                       quint64 rngBefore,
                       int promptsBefore,
                       bool combat,
                       int tokenSource,
                       int tokenIndex)
{
    const int refusalsBefore = promptsClosedByRefusal;
    answerPrompts(); // a resolve paused on a prompt is finished first
    if (failed) {
        return;
    }
    if (promptsClosedByRefusal != refusalsBefore) {
        return; // the resolve was refused and recorded nothing: there is no resolve of this command to undo
    }
    const bool soft = promptsAnswered > promptsBefore;
    const bool usedRng = seededRng.calls != rngBefore;
    const int answeredAtPost = promptsAnswered;
    const Dump post = dumpState();
    (combat ? result.probesCombatDamage : result.probesResolve) += 1;
    GameCommand undo;
    auto *undoCmd = undo.MutableExtension(Command_UndoResolve::ext);
    {
        // The resolve and the state-based actions after it are separate undo records: undo back to the first record
        // this command made, or a plain undo takes only the "State-based action" one (server_sba.cpp runAdvisorySbas).
        static const QRegularExpression histId(QStringLiteral("^game resolve_history id: (\\d+)$"));
        int preMax = -1;
        for (const QString &l : pre.lines) {
            const QRegularExpressionMatch m = histId.match(l);
            if (m.hasMatch()) {
                preMax = qMax(preMax, m.captured(1).toInt());
            }
        }
        const Event_GameStateChanged hist = SimGameAccess::snapshot(game, players[viewerSeat()], true);
        int firstNew = -1, newCount = 0;
        for (const ServerInfo_ResolveHistoryEntry &e : hist.resolve_history()) {
            if (e.id() > preMax && !e.is_step()) {
                ++newCount;
                firstNew = firstNew < 0 ? int(e.id()) : qMin(firstNew, int(e.id()));
            }
        }
        if (newCount >= 2) {
            undoCmd->set_to_record_id(firstNew);
        }
        newHistoryRecords = newCount;
    }
    const int undoRecords = newHistoryRecords;
    if (send(seat, undo, "probe: undo " + subject) != Response::RespOk) {
        // A refused undo must change nothing.
        const QString diff = compareDumps(post, dumpState(), true);
        if (!diff.isEmpty() && refusedUndoIsPartialRewind(undoRecords)) {
            // By design a multi-record undo stops at the record it can't undo and the later ones stay undone. The probe
            // keeps no per-record snapshots to check where it stopped, so this is a probe limit, not a gap.
            ++result.probeUndoPartial;
        } else if (!diff.isEmpty()) {
            reportProbe("refused-undo-changed-state", subject, diff, soft);
        } else {
            ++result.probeUndoRefused;
        }
        return;
    }
    if (rewindvote::isPending(game)) {
        // The range holds another player's entries: the undo only asked them. Approve as every other seat, the way a
        // cooperative opponent would, and note it: an undo of a player's own command should not need to ask.
        ++result.probeRewindVotes;
        for (int p = 0; p < SEATS; ++p) {
            if (p != seat && players[p] && !players[p]->getConceded() && rewindvote::isPending(game)) {
                GameCommand vote;
                vote.MutableExtension(Command_RewindVote::ext)->set_vote(Command_RewindVote::APPROVE);
                send(p, vote, "probe: approve the rewind of " + subject);
            }
        }
        if (rewindvote::isPending(game)) {
            reportProbe(combat ? "undo-combat-damage" : "undo-resolve", subject,
                        "the rewind vote stayed open after every seat approved", soft);
            return;
        }
    }
    const Dump afterUndo = dumpState();
    const QString undone = compareDumps(withoutPushedOutResolve(pre, post, afterUndo), afterUndo, !usedRng);
    newHistoryRecords = 0; // only the undo-to-pre comparison spans the probed command's new records
    if (!undone.isEmpty()) {
        if (lastIdOnly) {
            // Everything is back where it was, under another id: a finding of its own, and the probe plays on.
            probeFinding("undo_id_changed",
                         "undo probe: undo of " + subject + " gave cards back under different ids:\n" + undone);
        } else {
            reportProbe(combat ? "undo-combat-damage" : "undo-resolve", subject, undone, soft);
            return;
        }
    }
    GameCommand redo = command;
    if (tokenSource >= 0 && !combat) {
        // The dropped trigger came back under a new id: resolve that one.
        for (const Server_Card *c : zone(seat, ZoneNames::STACK)->getCards()) {
            ServerInfo_Card ci;
            const_cast<Server_Card *>(c)->getInfo(&ci);
            if (ci.ability_token() && ci.ability_source_id() == tokenSource && ci.ability_index() == tokenIndex) {
                redo.MutableExtension(Command_ResolveCard::ext)->set_card_id(c->getId());
                break;
            }
        }
    }
    const int replaySize = answeredAtPost - promptsBefore;
    replayAnswers = answerLog.mid(promptsBefore, replaySize);
    replayPicks = answerPicks.mid(promptsBefore, replaySize);
    replayUsed = 0;
    send(seat, redo, "probe: redo " + subject);
    answerPrompts();
    // A mode answer the server refused (no legal target) leaves the spell on the stack: resolve it again, with the
    // next option, so the probe does not hand an unresolved spell back to the bot every time.
    for (int again = 0; again < 4 && !failed && promptsClosedByRefusal != refusalsBefore; ++again) {
        const int seen = promptsClosedByRefusal;
        send(seat, redo, "probe: redo again " + subject);
        answerPrompts();
        if (promptsClosedByRefusal == seen) {
            break;
        }
    }
    const bool replayedAll = replaySize > 0 && replayUsed == replaySize;
    replayAnswers.clear();
    replayPicks.clear();
    if ((!soft || replayedAll) && !usedRng) {
        const QString redone =
            compareDumps(withResolveIdsByPosition(post), withResolveIdsByPosition(dumpState()), true);
        if (!redone.isEmpty() && !lastIdOnly) {
            reportProbe(combat ? "redo-combat-damage" : "redo-resolve", subject, redone, false);
        }
    }
}

void Sim::probeMana(int seat, const GameCommand &tap, const QString &subject, const Dump &pre)
{
    ++result.probesMana;
    const Dump post = dumpState();
    GameCommand undo;
    undo.MutableExtension(Command_UndoMana::ext);
    if (send(seat, undo, "probe: undo mana " + subject) != Response::RespOk) {
        reportProbe("undo-mana-refused", subject, "  Command_UndoMana was refused right after a successful tap", false);
        return;
    }
    const QString undone = compareDumps(pre, dumpState(), true);
    if (!undone.isEmpty()) {
        reportProbe("undo-mana", subject, undone, false);
        return;
    }
    send(seat, tap, "probe: redo mana " + subject);
    const QString redone = compareDumps(post, dumpState(), true);
    if (!redone.isEmpty()) {
        reportProbe("redo-mana", subject, redone, false);
    }
}

GameCommand Sim::adversarialAnswer(const ServerInfo_Prompt &prompt)
{
    GameCommand c;
    auto *cmd = c.MutableExtension(Command_PromptResponse::ext);
    cmd->set_prompt_id(prompt.prompt_id());
    const int n = prompt.options_size();
    QList<int> order;
    for (int i = 0; i < n; ++i) {
        order << i;
    }
    for (int i = n - 1; i > 0; --i) {
        order.swapItemsAt(i, pickIndex(i + 1));
    }
    switch (prompt.kind()) {
        case ServerInfo_Prompt::DIVIDE: {
            int left = int(prompt.total()) - n * int(prompt.min());
            if (left < 0 || n == 0) {
                break;
            }
            QList<int> amounts;
            for (int i = 0; i < n; ++i) {
                amounts << int(prompt.min());
            }
            for (int i = 0; i < n && left > 0; ++i) {
                const int give = i == n - 1 || coin(40) ? left : int(botRng.rand(0, left));
                amounts[order[i]] += give;
                left -= give;
            }
            for (int a : amounts) {
                cmd->add_amount(a);
            }
            break;
        }
        case ServerInfo_Prompt::PICK_AMOUNTS: {
            int cap = 0;
            for (const auto &o : prompt.options()) {
                cap += int(o.max());
            }
            int left = coin() ? int(prompt.min()) : (prompt.max() > 0 ? qMin(int(prompt.max()), cap) : cap);
            QList<int> amounts(n, 0);
            for (int idx : order) {
                const int give = qMin(left, int(prompt.options(idx).max()));
                amounts[idx] = give;
                left -= give;
            }
            for (int a : amounts) {
                cmd->add_amount(a);
            }
            break;
        }
        case ServerInfo_Prompt::ORDER_CARDS:
            for (int idx : order) {
                cmd->add_option(unsigned(idx));
            }
            break;
        case ServerInfo_Prompt::UNLESS_PAY: {
            int decline = n - 1;
            for (int i = 0; i < n; ++i) {
                if (QString::fromStdString(prompt.options(i).label()).contains("decline", Qt::CaseInsensitive)) {
                    decline = i;
                }
            }
            if (n > 0) {
                cmd->add_option(unsigned(decline));
            }
            break;
        }
        default: {
            int lo = int(prompt.min());
            int hi = prompt.max() >= prompt.min() && prompt.max() > 0 ? qMin(int(prompt.max()), n) : n;
            if (prompt.kind() == ServerInfo_Prompt::CONFIRM) {
                lo = hi = 1;
            }
            lo = qMin(lo, n);
            hi = qMax(lo, qMin(hi, n));
            const int count = coin(35) ? lo : coin(50) ? hi : lo + pickIndex(hi - lo + 1);
            for (int i = 0; i < count; ++i) {
                cmd->add_option(unsigned(order[i]));
            }
            break;
        }
    }
    return c;
}

void Sim::probeFinding(const QString &outcome, const QString &detail)
{
    if (finding.isEmpty()) {
        // A refusal the rules require is a limit of the probe, not a gap: no scenario, no ledger entry.
        const bool limit = outcome == "support_mismatch" && refusalIsByTheRules(detail, arrowFromServerList);
        finding = (limit ? QString("probe_limit") : outcome) + "|" + detail;
        result.findingStep = findingStepFor(result.probeSteps, detail);
    }
}

DeckFile Sim::probeDeck(const QString &label, const QMap<QString, int> &counts)
{
    DeckFile d;
    d.path = label;
    d.counts = counts;
    QString xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<cockatrice_deck "
                  "version=\"1\">\n<deckname>probe</deckname>\n<zone name=\"main\">\n";
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        QString n = it.key();
        n.replace("&", "&amp;").replace("'", "&apos;").replace("\"", "&quot;").replace("<", "&lt;");
        xml += QString("<card number=\"%1\" name=\"%2\"/>\n").arg(it.value()).arg(n);
    }
    d.text = xml + "</zone>\n</cockatrice_deck>\n";
    return d;
}

Server_Card *Sim::findNamed(int seat, const QString &name, const QStringList &zones, const QSet<int> &exclude) const
{
    for (const QString &z : zones) {
        Server_CardZone *zn = zone(seat, z.toLatin1().constData());
        if (!zn) {
            continue;
        }
        for (Server_Card *c : zn->getCards()) {
            if (c->getName() == name && !exclude.contains(c->getId())) {
                return c;
            }
        }
    }
    return nullptr;
}

Server_Card *Sim::bring(int seat, const QString &name, const char *to, const QSet<int> &exclude)
{
    Server_Card *c = findNamed(seat, name, {ZoneNames::HAND, ZoneNames::DECK}, exclude);
    if (!c) {
        return nullptr;
    }
    const int id = c->getId();
    const QString fromName = c->getZone() ? c->getZone()->getName() : QString(ZoneNames::HAND);
    Server_CardZone *dest = zone(seat, to);
    if (fromName == QString(to) || !dest) {
        return c;
    }
    QSet<int> before; // a card gets a new id when it changes zone
    for (Server_Card *d : dest->getCards()) {
        before.insert(d->getId());
    }
    // A hidden library names its cards by position, not by id.
    const int ref = fromName == QString(ZoneNames::DECK) ? int(c->getZone()->getCards().indexOf(c)) : id;
    send(seat, moveCmd(seat, fromName.toLatin1().constData(), to, ref), "setup " + name);
    for (Server_Card *d : dest->getCards()) {
        if (!before.contains(d->getId()) && d->getName() == name) {
            return d;
        }
    }
    if (qEnvironmentVariableIsSet("SIM_TRACE")) {
        for (Server_Card *d : dest->getCards()) {
            std::cerr << "bring: dest has " << d->getId() << " " << d->getName().toStdString() << std::endl;
        }
    }
    return nullptr;
}

bool Sim::fillPool(int me, const QString &cost, int skipCardId, int &tapped)
{
    CardFacts f;
    for (const QString &tok : cost.split(' ', Qt::SkipEmptyParts)) {
        bool ok = false;
        const int n = tok.toInt(&ok);
        if (ok) {
            f.generic += n;
        } else if (tok == "X") {
            f.generic += 1; // X = 1
        } else if (tok.size() == 1 && QString("WUBRG").contains(tok[0])) {
            f.colored << tok[0];
        }
    }
    QList<Source> sources;
    for (const Source &s : sourcesOf(me)) {
        if (s.id != skipCardId) {
            sources << s;
        }
    }
    Plan plan;
    if (!planMana(f, sources, plan)) {
        return false;
    }
    for (int i = 0; i < plan.taps.size(); ++i) {
        GameCommand tap;
        auto *t = tap.MutableExtension(Command_TapForMana::ext);
        t->set_card_id(plan.taps[i].id);
        t->set_ability_index(0);
        if (plan.taps[i].produces == "Any" || plan.taps[i].produces.size() > 1) {
            t->add_choice(plan.letters[i].toStdString());
        }
        if (send(me, tap, "tap for " + plan.letters[i]) != Response::RespOk) {
            return false;
        }
        ++tapped;
    }
    return true;
}

void Sim::runProbe()
{
    const QString card = opt.probeCard;
    const QStringList basics = {"Plains", "Island", "Swamp", "Mountain", "Forest"};
    QMap<QString, int> a, b, c;
    a[card] += 2;
    a["Grizzly Bears"] += 1; // something of mine for "target creature you control" spells
    const QString probeScript = readFile(opt.cards + "/" + scriptFile(card));
    const bool needsSpell =
        probeScript.contains("TargetType$ Spell") || probeScript.contains("ValidTgts$ Card.inZoneStack");
    // A counterspell needs a spell to aim at: cast one first and leave it on the stack. A creature spell when the
    // script targets creature spells, else a bolt.
    const bool needsCreatureSpell =
        needsSpell &&
        QRegularExpression("TargetType\\$ Spell[^\\n]*ValidTgts\\$ [^|\\n]*(?<!non)(Creature|Permanent)|ValidTgts\\$ "
                           "[^|\\n]*(?<!non)(Creature|Permanent)[^\\n]*TargetType\\$ Spell")
            .match(probeScript)
            .hasMatch();
    const QString precastName = needsCreatureSpell ? "Grizzly Bears" : "Lightning Bolt";
    if (needsSpell) {
        a[precastName] += 1;
    }
    // Targets a script may ask for beyond a creature: an artifact creature with flying, and an instant, a sorcery and a
    // creature in each graveyard (what "target card in a graveyard" scripts need).
    for (QMap<QString, int> *deck : {&a, &b}) {
        (*deck)["Ornithopter"] += 1;
        (*deck)["Lightning Bolt"] += 1;
        (*deck)["Divination"] += 1;
        (*deck)["Grizzly Bears"] += 1;
    }
    b["Grizzly Bears"] += 2;
    for (const QString &n : basics) {
        a[n] += 8;
        b[n] += 4;
        c[n] += 8;
    }
    decks[0] = probeDeck("probe-" + card, a);
    decks[1] = probeDeck("probe-opp", b);
    decks[2] = probeDeck("probe-c", c);
    decks[3] = probeDeck("probe-d", c);
    if (const QString err = loadScripts(); !err.isEmpty()) {
        fail("setup", err);
        return;
    }
    if (!startGame()) {
        return;
    }
    turnActions = 0;
    const CardFacts cf = facts.value(card);
    // Table: four of each basic for A (untapped), two vanilla creatures for B.
    for (const QString &n : basics) {
        for (int k = 0; k < 4 && !failed; ++k) {
            if (!bring(0, n, ZoneNames::TABLE)) {
                fail("setup", "no basic " + n);
                return;
            }
        }
    }
    if (!bring(0, "Grizzly Bears", ZoneNames::TABLE)) {
        fail("setup", "no Grizzly Bears for the probing player");
        return;
    }
    for (int seat = 0; seat < 2 && !failed; ++seat) {
        if (!bring(seat, "Ornithopter", ZoneNames::TABLE)) {
            fail("setup", "no Ornithopter");
            return;
        }
        for (const char *g : {"Lightning Bolt", "Divination", "Grizzly Bears"}) {
            if (!bring(seat, g, ZoneNames::GRAVE)) {
                fail("setup", QString("no %1 for the graveyard").arg(g));
                return;
            }
        }
    }
    for (int k = 0; k < 2 && !failed; ++k) {
        if (!bring(1, "Grizzly Bears", ZoneNames::TABLE)) {
            fail("setup", "no Grizzly Bears for the opponent");
            return;
        }
    }
    if (failed) {
        return;
    }
    // Support verdict by name.
    int status = Response_CardSupport::NO_SCRIPT;
    {
        GameCommand q;
        q.MutableExtension(Command_QueryCardSupport::ext)->set_card_name(card.toStdString());
        send(0, q, "query support " + card);
        if (auto *re = dynamic_cast<Response_CardSupport *>(lastRc->getResponseExtension())) {
            status = re->status();
        }
    }
    const bool automated = status == Response_CardSupport::AUTOMATED || status == Response_CardSupport::PARTIAL;
    // The card: a second copy on the battlefield (not summoning sick) unless it is a Saga, then one copy in hand. The
    // second goes first: its enters-the-battlefield trigger may discard ("each player discards a card"), and it must
    // not take the copy the probe is about to cast.
    const bool saga = readFile(opt.cards + "/" + scriptFile(card)).contains("Saga");
    Server_Card *second = nullptr;
    // A card with X in its cost has no second copy: put onto the battlefield uncast, its enters-trigger has no X the
    // server can work out.
    if (!saga && !cf.isLand && !cf.isInstant && cf.xCount == 0) {
        second = bring(0, card, ZoneNames::TABLE);
        if (second) {
            second->setSummoningSick(false);
        }
    }
    resolveStack(); // enters-the-battlefield offers of the second copy
    answerPrompts();
    Server_Card *inHand = bring(0, card, ZoneNames::HAND);
    if (!inHand) {
        // The second copy's enters-the-battlefield effect (draw, then discard the hand) can have taken the copy meant
        // for the hand: take it back from the graveyard.
        if (Server_Card *gone = findNamed(0, card, {ZoneNames::GRAVE}, {})) {
            const QSet<int> before = [&]() {
                QSet<int> ids;
                for (Server_Card *h : zone(0, ZoneNames::HAND)->getCards()) {
                    ids.insert(h->getId());
                }
                return ids;
            }();
            send(0, moveCmd(0, ZoneNames::GRAVE, ZoneNames::HAND, gone->getId()),
                 "setup " + card + " back from the graveyard");
            for (Server_Card *h : zone(0, ZoneNames::HAND)->getCards()) {
                if (!before.contains(h->getId()) && h->getName() == card) {
                    inHand = h;
                }
            }
        }
    }
    if (!inHand) {
        fail("setup", "card not found in the deck");
        return;
    }
    const int handId = inHand->getId();
    newPhase(MAIN1);
    resolveStack(); // what the step change offered (an upkeep trigger of the second copy): the probe's own cast needs
                    // an empty stack
    answerPrompts();
    // The counterspell target is part of the scenario: the bolt starts in hand and its cast is a recorded step.
    Server_Card *bolt = nullptr;
    if (needsSpell && !failed) {
        bolt = bring(0, precastName, ZoneNames::HAND);
        if (!bolt) {
            fail("setup", "no " + precastName + " to precast as the target of " + card);
            return;
        }
    }
    if (failed) {
        return;
    }
    probeCommandsFrom = int(commandLog.size());
    result.probeStart = snapshotStart(card);
    recordSteps = true;
    // A permanent with a counter ABILITY (no spell ability of its own) is cast first: the bolt waits on the stack for
    // its activation, because a sorcery-speed permanent cannot be cast over a spell.
    const bool deferBolt = bolt && !probeScript.contains("A:SP$");
    auto castBolt = [&]() {
        {
            holdOnStack = true;
            const bool boltCast = cast(0, bolt);
            holdOnStack = false;
            if (!boltCast || failed) {
                if (!failed) {
                    fail("setup", "the precast Lightning Bolt for " + card + " was not cast: " + castWhy);
                }
                return false;
            }
            bool onStack = false;
            for (const Server_Card *sc : zone(0, ZoneNames::STACK)->getCards()) {
                onStack = onStack || sc->getName() == precastName;
            }
            if (!onStack) {
                fail("setup", "the precast Lightning Bolt for " + card + " is not on the stack");
                return false;
            }
        }
        return true;
    };
    if (bolt && !deferBolt && !castBolt()) {
        return;
    }
    const int notesBefore = int(notes.size());
    resolveProbeBudget = 2;
    if (!cf.unplayable
             .isEmpty()) { // a Vanguard, Conspiracy, Stickers... card is never cast from a hand: nothing to resolve
        probeFinding("manual", "not a playable card type (" + cf.unplayable + ")");
        return;
    }
    // Cast (or play) the copy in hand.
    inHand = zone(0, ZoneNames::HAND)->getCard(handId);
    bool played = false;
    if (!inHand) {
        fail("setup", "the card left the hand during setup");
    } else if (cf.isLand) {
        played =
            send(0, moveCmd(0, ZoneNames::HAND, ZoneNames::TABLE, handId), "play land " + card) == Response::RespOk;
        if (!played) {
            probeFinding(automated ? "support_mismatch" : "manual",
                         "land play refused, code " + QString::number(int(lastCode)));
        }
        resolveStack();
    } else {
        played = cast(0, inHand);
        if (!played && !failed) {
            if (castWhy == "no_script") {
                probeFinding("manual", "no script");
            } else if (castWhy.startsWith("targets_unsupported")) {
                probeFinding("manual",
                             "valid targets: " + castWhy.mid(21)); // the server answered "can't tell", with its reason
            } else if (castWhy == "cast_refused" || castWhy == "unpaid") {
                probeFinding(
                    automated ? "support_mismatch" : "manual",
                    castWhy + ": " +
                        (result.refusals.isEmpty() ? QString("code %1").arg(int(lastCode)) : result.refusals.last()));
            } else {
                probeFinding("stall",
                             castWhy + (cf.castable ? "" : " (cost the bot does not plan: X, hybrid or Phyrexian)"));
            }
        }
    }
    answerPrompts();
    for (int i = notesBefore; i < notes.size() && !failed; ++i) {
        if (notes[i].startsWith("RESOLVE_REFUSED")) {
            probeFinding(automated ? "support_mismatch" : "manual", notes[i]);
        }
    }
    if (failed) {
        return;
    }
    // Lore counters on the cast permanent.
    Server_Card *cast =
        findNamed(0, card, {ZoneNames::TABLE},
                  second ? QSet<int>{second->getId()} : QSet<int>{}); // a card gets a new id on entering
    if (opt.probeLore > 0 && cast) {
        GameCommand lore;
        auto *lc = lore.MutableExtension(Command_SetCardCounter::ext);
        lc->set_zone(ZoneNames::TABLE);
        lc->set_card_id(cast->getId());
        lc->set_counter_type("lore");
        lc->set_counter_value(opt.probeLore);
        resolveProbeBudget = 2;
        send(0, lore, "set lore " + QString::number(opt.probeLore));
        resolveStack();
        answerPrompts();
    }
    if (deferBolt && !failed && !castBolt()) {
        return;
    }
    // Activate each activated ability once: on the second copy when there is one, else on the cast permanent.
    Server_Card *host = second ? second : cast;
    if (host && !failed) {
        GameCommand q;
        auto *qc = q.MutableExtension(Command_QueryCardSupport::ext);
        qc->set_card_name(card.toStdString());
        qc->set_card_id(unsigned(host->getId()));
        send(0, q, "query abilities " + card);
        QList<Response_CardSupport::Ability> abilities;
        if (auto *re = dynamic_cast<Response_CardSupport *>(lastRc->getResponseExtension())) {
            for (const auto &ab : re->abilities()) {
                abilities << ab;
            }
        }
        int hostId = host->getId();
        bool activatedAny = false;
        bool loyaltyUsed = false;
        for (const auto &ab : abilities) {
            if (failed) {
                break;
            }
            // The hang budget guards one ability's activation, not the whole card: a card with many abilities (each
            // undo-probed and re-answered) legitimately sends more than a phase's budget of commands.
            phaseActions = 0;
            turnActions = 0;
            const QString az = QString::fromStdString(ab.zone());
            if (ab.is_mana_ability() || ab.is_cycling() || (!az.isEmpty() && az != "table")) {
                continue;
            }
            const QString label =
                QString("ability %1 \"%2\"%3")
                    .arg(ab.ability_index())
                    .arg(QString::fromStdString(ab.cost()), ab.ability_key().empty() ? "" : " (granted)");
            const QString scriptLine =
                ab.ability_key().empty() ? abilityLine(card, QString::fromStdString(ab.cost())) : QString();
            // An ability that says ActivationZone$ without the battlefield (Channel, Cycling-like) is not an
            // on-battlefield ability.
            const QString actZone = lineParam(scriptLine, "ActivationZone");
            if (!actZone.isEmpty() && !actZone.contains("Battlefield", Qt::CaseInsensitive)) {
                continue;
            }
            host = zone(0, ZoneNames::TABLE)->getCard(hostId);
            if (!host && activatedAny) {
                // An earlier ability sacrificed this copy: the next one runs on the other copy, if any is left.
                host = findNamed(0, card, {ZoneNames::TABLE});
                if (host) {
                    hostId = host->getId();
                    host->setSummoningSick(false);
                } else {
                    break; // every copy was spent by earlier abilities; not a finding
                }
            }
            if (!host) {
                // The card's own enters-the-battlefield trigger (or an earlier ability) moved this copy away: use the
                // other copy, if any.
                host = findNamed(0, card, {ZoneNames::TABLE});
                if (!host) {
                    break; // every copy is gone by the card's own doing; not a finding
                }
                hostId = host->getId();
                host->setSummoningSick(false);
            }
            // CR 606.3: one loyalty ability per planeswalker per turn. A fresh copy (out and back in) has not activated
            // yet.
            if (QString::fromStdString(ab.cost()).contains("/LOYALTY>")) {
                if (loyaltyUsed) {
                    send(0, moveCmd(0, ZoneNames::TABLE, ZoneNames::HAND, hostId),
                         "bounce for a fresh loyalty activation");
                    Server_Card *fresh = bring(0, card, ZoneNames::TABLE);
                    if (!fresh) {
                        break;
                    }
                    fresh->setSummoningSick(false);
                    hostId = fresh->getId();
                    resolveStack();
                    answerPrompts();
                    host = zone(0, ZoneNames::TABLE)->getCard(hostId);
                    if (!host) {
                        break;
                    }
                }
                loyaltyUsed = true;
                // A minus ability the printed loyalty cannot pay is not a server fault: give the walker the loyalty (a
                // recorded step).
                static const QRegularExpression minus("SubCounter<(\\d+)/LOYALTY>");
                const QRegularExpressionMatch lm = minus.match(QString::fromStdString(ab.cost()));
                const int need = lm.hasMatch() ? lm.captured(1).toInt() : 0;
                Server_Card *walker = zone(0, ZoneNames::TABLE)->getCard(hostId);
                if (need > 0 && walker &&
                    walker->getCounters().value(walker->counterIdForType(QStringLiteral("loyalty")), 0) < need) {
                    GameCommand give;
                    auto *gc = give.MutableExtension(Command_SetCardCounter::ext);
                    gc->set_zone(ZoneNames::TABLE);
                    gc->set_card_id(hostId);
                    gc->set_counter_type("loyalty");
                    gc->set_counter_value(need);
                    send(0, give, "give loyalty " + QString::number(need));
                }
            }
            // ActivationPhases$: the ability can only be activated in that step (Magus of the Mirror: your upkeep).
            int actPhase = MAIN1;
            {
                const QString ph =
                    lineParam(scriptLine, "ActivationPhases").section(QRegularExpression("[,>-]"), 0, 0).trimmed();
                static const QMap<QString, int> phases = {{"Upkeep", 1},      {"Draw", 2},  {"Main1", 3},
                                                          {"BeginCombat", 4}, {"Main2", 9}, {"End of Turn", 10}};
                actPhase = phases.value(ph, MAIN1);
            }
            // Every path out of this iteration (cannot afford, summoning-sick, refused, break) goes back to main 1.
            const auto restorePhase = qScopeGuard([&]() {
                if (actPhase != MAIN1) {
                    newPhase(MAIN1);
                }
            });
            if (actPhase != MAIN1) {
                newPhase(actPhase);
                resolveStack();
                answerPrompts();
                host = zone(0, ZoneNames::TABLE)->getCard(hostId);
                if (!host) {
                    break;
                }
            }
            if (host->getTapped()) {
                GameCommand untap;
                auto *cmd = untap.MutableExtension(Command_SetCardAttr::ext);
                cmd->set_zone(ZoneNames::TABLE);
                cmd->set_card_id(host->getId());
                cmd->set_attribute(AttrTapped);
                cmd->set_attr_value("0");
                send(0, untap, "untap before " + label);
            }
            int tapped = 0;
            const QString cost = QString::fromStdString(ab.cost());
            bool paid = fillPool(0, cost, host->getId(), tapped);
            if (!paid) {
                // The cast (and earlier abilities) tapped the lands: a player untaps for the next ability. A recorded
                // step each.
                QList<QPair<int, QString>> tappedSources; // ids first: an untap can change the zone under the loop
                for (Server_Card *land : zone(0, ZoneNames::TABLE)->getCards()) {
                    if (land->getTapped() && land->getId() != host->getId() &&
                        !facts.value(land->getName()).produces.isEmpty()) {
                        tappedSources << qMakePair(land->getId(), land->getName());
                    }
                }
                for (const auto &src : tappedSources) {
                    GameCommand untapLand;
                    auto *uc = untapLand.MutableExtension(Command_SetCardAttr::ext);
                    uc->set_zone(ZoneNames::TABLE);
                    uc->set_card_id(src.first);
                    uc->set_attribute(AttrTapped);
                    uc->set_attr_value("0");
                    send(0, untapLand, "untap " + src.second + " for " + label);
                }
                host = zone(0, ZoneNames::TABLE)->getCard(hostId);
                if (!host) {
                    break;
                }
                paid = fillPool(0, cost, host->getId(), tapped);
            }
            if (!paid) {
                probeFinding("stall", "cannot afford " + label);
                continue;
            }
            const QStringList costParts = cost.split(' ', Qt::SkipEmptyParts);
            const bool granted = !ab.ability_key().empty();
            // A printed {T}/{Q} stays by hand (the server does not tap it): the probe acts like a player and
            // taps/untaps it itself, when legal (untapped, not summoning-sick). Only a granted ability is expected to
            // be paid by the server.
            const bool hasTap = granted && costParts.contains("T");
            if (!granted && (costParts.contains("T") || costParts.contains("Q"))) {
                const bool wantTap = costParts.contains("T");
                if (wantTap && host->getSummoningSick()) {
                    continue; // not legal: summoning-sick without haste (not a finding)
                }
                GameCommand hand;
                auto *hc = hand.MutableExtension(Command_SetCardAttr::ext);
                hc->set_zone(ZoneNames::TABLE);
                hc->set_card_id(host->getId());
                hc->set_attribute(AttrTapped);
                hc->set_attr_value(wantTap ? "1" : "0");
                if (!wantTap) {
                    GameCommand pre = hand; // {Q} needs a tapped permanent to begin with
                    pre.MutableExtension(Command_SetCardAttr::ext)->set_attr_value("1");
                    send(0, pre, "tap before " + label);
                }
                send(0, hand, QString(wantTap ? "tap " : "untap ") + "by hand for " + label);
            }
            GameCommand act;
            auto *ac = act.MutableExtension(Command_ActivateAbility::ext);
            ac->set_card_id(host->getId());
            if (ab.ability_key().empty()) {
                ac->set_ability_index(ab.ability_index());
            } else {
                ac->set_ability_key(ab.ability_key());
            }
            ac->set_pay_cost(true);
            if (cost.contains('X')) {
                ac->set_x(1);
            }
            resolveProbeBudget = 2;
            const int notesBeforeAb = int(notes.size());
            const int stackBefore = int(zone(0, ZoneNames::STACK)->getCards().size());
            if (send(0, act, "activate " + label) != Response::RespOk) {
                probeFinding(ab.automated() ? "support_mismatch" : "manual",
                             label + " refused, code " + QString::number(int(lastCode)) +
                                 (lastRefusalReason.isEmpty() ? "" : ": server: " + lastRefusalReason) +
                                 (ab.reason().empty() ? "" : ": support: " + QString::fromStdString(ab.reason())));
                for (int i = 0; i < tapped; ++i) {
                    GameCommand undo;
                    undo.MutableExtension(Command_UndoMana::ext);
                    send(0, undo, "undo mana");
                }
                continue;
            }
            Server_Card *after = zone(0, ZoneNames::TABLE)->getCard(host->getId());
            if (hasTap && after && !after->getTapped()) {
                probeFinding("support_mismatch",
                             label +
                                 ": the cost {T} was not paid by the server (tap it by hand), though support says " +
                                 (ab.automated() ? "automated" : "manual"));
            }
            if (int(zone(0, ZoneNames::STACK)->getCards().size()) <= stackBefore) {
                probeFinding("stall", label + ": accepted but nothing was put on the stack");
            }
            activatedAny = true;
            resolveStack();
            answerPrompts();
            for (int ni = notesBeforeAb; ni < notes.size() && !failed; ++ni) {
                if (notes[ni].startsWith("RESOLVE_REFUSED")) {
                    probeFinding(ab.automated() ? "support_mismatch" : "manual", notes[ni]);
                }
            }
        }
    }
    if (failed) {
        return;
    }
    if (!opt.noAttack && cf.isCreature && !failed) {
        probeAttack(card);
    }
    if (failed) {
        return;
    }
    if (automated) {
        probeTriggers(card);
    }
    if (failed) {
        return;
    }
    // Next turn once.
    newPhase(END_STEP);
    discardToSeven(0);
    checkEliminations();
    passTurn();
    checkpoint(true);
}

Sim::AttackTrigger Sim::attackTriggerOf(const QString &script)
{
    static const QRegularExpression conditional(
        "\\b(IsPresent|Present\\w*|CheckSVar|Condition\\w*|Alone|Attacked\\w*|ValidDefender|Defender\\w*|NumAttackers|"
        "Metalcraft|Threshold|Delirium|Revolt|OpponentTurn|PlayerTurn|DayTime|Phase|TriggerPhases|Secondary|Unless\\w*)"
        "\\$");
    static const QRegularExpression keyword("^K:(Firebending|Annihilator|Battle cry|Myriad|Melee)\\b");
    AttackTrigger t;
    QStringList lines = script.split('\n');
    for (QString line : lines) {
        line = line.trimmed();
        if (line == "ALTERNATE") {
            break; // the other face is not the one on the battlefield
        }
        if (keyword.match(line).hasMatch()) {
            t.kind = 2;
            t.mana = t.mana || line.startsWith("K:Firebending");
            continue;
        }
        if (!line.startsWith("T:")) {
            continue;
        }
        const QString body = line.mid(2);
        if (lineParam(body, "Mode") != "Attacks") {
            continue;
        }
        const QStringList valid = lineParam(body, "ValidCard").split(',');
        if (!valid.contains("Card.Self") && !valid.contains("Creature.Self")) {
            continue;
        }
        const QString zones = lineParam(body, "TriggerZones");
        if (!zones.isEmpty() && !zones.contains("Battlefield")) {
            continue;
        }
        const bool plain = valid.size() == 1 && !body.contains(conditional);
        t.kind = qMax(t.kind, plain ? 2 : 1);
        const QString exec = lineParam(body, "Execute");
        for (const QString &l : lines) {
            if (!exec.isEmpty() && l.startsWith("SVar:" + exec + ":")) {
                t.mana = t.mana || l.contains("DB$ Mana");
            }
        }
    }
    return t;
}

int Sim::stackTotal() const
{
    int n = 0;
    for (int i = 0; i < SEATS; ++i) {
        n += zone(i, ZoneNames::STACK) ? int(zone(i, ZoneNames::STACK)->getCards().size()) : 0;
    }
    return n;
}

void Sim::probeAttack(const QString &card)
{
    const QString script = readFile(opt.cards + "/" + scriptFile(card));
    const AttackTrigger trig = attackTriggerOf(script);
    if (trig.kind == 0 || game->turn().getActivePlayer() != 0 || players[1]->getConceded()) {
        return;
    }
    Server_Card *atk = nullptr;
    for (Server_Card *c : zone(0, ZoneNames::TABLE)->getCards()) {
        if (c->getName() == card && (!atk || (atk->getTapped() && !c->getTapped()))) {
            atk = c;
        }
    }
    if (!atk) {
        return; // an earlier ability spent every copy
    }
    const int atkId = atk->getId();
    const auto setAttr = [&](CardAttribute attr, const char *value, const QString &what) {
        GameCommand c;
        auto *cmd = c.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(atkId);
        cmd->set_attribute(attr);
        cmd->set_attr_value(value);
        return send(0, c, what) == Response::RespOk;
    };
    if (atk->getTapped()) {
        setAttr(AttrTapped, "0", "untap " + card + " to attack");
    }
    if (atk->getSummoningSick() && !setAttr(AttrSummoningSick, "0", "ready " + card + " to attack")) {
        atk->setSummoningSick(false);
    }
    ++result.probesAttack;
    attackSoft = true;
    const auto softOff = qScopeGuard([&]() { attackSoft = false; });
    resolveProbeBudget = 2;
    phaseActions = 0;
    turnActions = 0;
    newPhase(DECLARE_ATTACKERS);
    resolveStack();
    answerPrompts();
    if (failed) {
        return;
    }
    const int stackBefore = stackTotal();
    const int poolBefore = poolTotal(0);
    GameCommand declare;
    auto *dc = declare.MutableExtension(Command_DeclareAttacker::ext);
    dc->set_card_id(atkId);
    dc->set_defender_player_id(players[1]->getPlayerId());
    dc->set_defender_card_id(-1);
    if (send(0, declare, "attack with " + card) != Response::RespOk) {
        if (!script.contains("K:Defender") && !script.contains("CantAttack")) {
            probeFinding("support_mismatch", "attack refused, code " + QString::number(int(lastCode)) +
                                                 (lastRefusalReason.isEmpty() ? QString() : ": " + lastRefusalReason));
        }
        return;
    }
    ++result.attacks;
    bool offered = stackTotal() > stackBefore;
    GameCommand confirm;
    auto *cc = confirm.MutableExtension(Command_ConfirmCombat::ext);
    cc->set_step(Command_ConfirmCombat::ATTACKERS);
    cc->set_unconfirm(false);
    send(0, confirm, "confirm attackers");
    offered = offered || stackTotal() > stackBefore;
    if (!offered && trig.kind == 2 && !failed) {
        probeFinding("support_mismatch", "attack trigger not offered");
    }
    resolveStack();
    answerPrompts();
    if (qEnvironmentVariableIsSet("SIM_TRACE")) {
        std::cerr << "attack probe " << card.toStdString() << ": offered=" << offered << " pool " << poolBefore
                  << " -> " << poolTotal(0) << std::endl;
    }
    if (offered && trig.mana && trig.kind == 2 && opt.policy == "normal" && !failed && poolTotal(0) <= poolBefore) {
        probeFinding("support_mismatch", "attack trigger resolved but no mana was added");
    }
    if (failed) {
        return;
    }
    newPhase(DECLARE_BLOCKERS);
    resolveStack();
    GameCommand blocks;
    auto *bc = blocks.MutableExtension(Command_ConfirmCombat::ext);
    bc->set_step(Command_ConfirmCombat::BLOCKERS);
    bc->set_unconfirm(false);
    send(1, blocks, "no blocks");
    newPhase(COMBAT_DAMAGE);
    GameCommand damage;
    damage.MutableExtension(Command_DealCombatDamage::ext);
    const bool probe = sampleProbe();
    Dump pre;
    const quint64 rngBefore = seededRng.calls;
    const int promptsBefore = promptsAnswered;
    if (probe) {
        pre = dumpState();
    }
    if (send(0, damage, "combat damage") == Response::RespOk && probe) {
        probeResolve(0, damage, "combat damage", pre, rngBefore, promptsBefore, true);
    }
    answerPrompts();
    resolveStack();
    newPhase(8); // end of combat
    resolveStack();
    answerPrompts();
    checkEliminations();
}

void Sim::noteWatchedItems()
{
    if (watchName.isEmpty() || watchSeen) {
        return;
    }
    for (int i = 0; i < SEATS; ++i) {
        const Server_CardZone *z = zone(i, ZoneNames::STACK);
        for (const Server_Card *c : z ? z->getCards() : QList<Server_Card *>()) {
            watchSeen = watchSeen || c->getName() == watchName;
        }
    }
}

int Sim::filterAccepts(const QString &filter, const EventVariant &v, bool spell)
{
    if (filter.isEmpty()) {
        return 1;
    }
    bool unknown = false;
    for (const QString &alt : filter.split(',')) {
        bool ok = true;
        for (const QString &part : alt.split(QRegularExpression("[.+]"), Qt::SkipEmptyParts)) {
            if (part == "Card" || part == "Any" || part == "Permanent" || part == "Other" || part == "Spell" ||
                part == "Player") {
                continue;
            }
            if (part == "Creature") {
                ok = ok && (spell ? !v.spellInstant : v.creature);
            } else if (part == "Sorcery") {
                ok = false; // the probe casts no sorcery
            } else if (part == "Instant") {
                ok = ok && spell && v.spellInstant;
            } else if (part == "nonCreature") {
                ok = ok && (spell ? v.spellInstant : !v.creature);
            } else if (part == "YouCtrl" || part == "You") {
                ok = ok && v.seat == 0;
            } else if (part == "OppCtrl" || part == "Opponent" || part == "OppOwn") {
                ok = ok && v.seat != 0;
            } else if (part == "Token" || part == "token") {
                ok = ok && v.token;
            } else if (part == "nonToken" || part == "nontoken") {
                ok = ok && !v.token;
            } else {
                unknown = true; // Self, a subtype, a colour, a cmc comparison...
            }
        }
        if (ok && !unknown) {
            return 1;
        }
    }
    return unknown ? -1 : 0;
}

int Sim::phaseOfName(const QString &n)
{
    static const QMap<QString, int> m = {{"Untap", 0},        {"Upkeep", 1},      {"Draw", 2},
                                         {"Main1", 3},        {"BeginCombat", 4}, {"Main2", 9},
                                         {"End of Turn", 10}, {"EndOfTurn", 10},  {"EndCombat", 8}};
    return m.value(n.trimmed(), -1);
}

void Sim::untapLands(int seat)
{
    static const QStringList basics = {"Plains", "Island", "Swamp", "Mountain", "Forest"};
    QList<int> ids; // the zone changes under the commands: take the ids first
    for (const Server_Card *c : zone(seat, ZoneNames::TABLE)->getCards()) {
        if (c->getTapped() && basics.contains(c->getName())) {
            ids << c->getId();
        }
    }
    for (int id : ids) {
        GameCommand g;
        auto *cmd = g.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(id);
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value("0");
        send(seat, g, "untap for the trigger probe");
    }
}

bool Sim::makeTokens(int seat, int count)
{
    GameCommand g;
    auto *cmd = g.MutableExtension(Command_CreateToken::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_name("Soldier");
    cmd->set_color("w");
    cmd->set_pt("1/1");
    cmd->set_types("Token Creature Soldier");
    cmd->set_destroy_on_zone_change(true);
    cmd->set_x(0);
    cmd->set_y(0);
    cmd->set_count(count);
    return send(seat, g, "create token") == Response::RespOk;
}

void Sim::giveRedGreenLands(int seat)
{
    if (seat != 0) {
        for (const char *n : {"Mountain", "Forest"}) {
            for (int k = 0; k < 2; ++k) {
                bring(seat, n, ZoneNames::TABLE);
            }
        }
    }
    untapLands(seat);
}

Server_Card *Sim::fetchToHand(int seat, const QString &name)
{
    if (Server_Card *c = bring(seat, name, ZoneNames::HAND)) {
        return c;
    }
    Server_Card *g = findNamed(seat, name, {ZoneNames::GRAVE});
    if (!g ||
        send(seat, moveCmd(seat, ZoneNames::GRAVE, ZoneNames::HAND, g->getId()), "fetch " + name) != Response::RespOk) {
        return nullptr;
    }
    return findNamed(seat, name, {ZoneNames::HAND});
}

bool Sim::enterCreature(int seat)
{
    giveRedGreenLands(seat);
    Server_Card *b = fetchToHand(seat, "Grizzly Bears");
    return b && cast(seat, b);
}

bool Sim::castBoltFor(int seat)
{
    giveRedGreenLands(seat);
    Server_Card *b = fetchToHand(seat, "Lightning Bolt");
    return b && cast(seat, b);
}

bool Sim::killBears(int seat)
{
    Server_Card *b = findNamed(seat, "Grizzly Bears", {ZoneNames::TABLE});
    return b && send(seat, moveCmd(seat, ZoneNames::TABLE, ZoneNames::GRAVE, b->getId()), "kill Grizzly Bears") ==
                    Response::RespOk;
}

bool Sim::tryVariant(const QString &card, const EventVariant &v, bool *ran)
{
    resolveStack();
    answerPrompts();
    if (failed) {
        return false;
    }
    watchName = card;
    watchSeen = false;
    const auto off = qScopeGuard([&]() { watchName.clear(); });
    resolveProbeBudget = 0; // the trigger events are not undo-probed: the undo probe belongs to the card's own resolves
    *ran = v.run();
    noteWatchedItems();
    resolveStack();
    answerPrompts();
    noteWatchedItems();
    return watchSeen;
}

void Sim::probeTriggers(const QString &card)
{
    const QString script = readFile(opt.cards + "/" + scriptFile(card));
    if (script.isEmpty() || game->turn().getActivePlayer() != 0 || players[1]->getConceded()) {
        return;
    }
    QSet<QString> seenModes;
    QStringList lines, phaseLines; // Phase triggers last: they may pass whole turns
    for (QString line : script.split('\n')) {
        line = line.trimmed();
        if (line == "ALTERNATE") {
            break;
        }
        if (line.startsWith("T:")) {
            (lineParam(line.mid(2), "Mode") == "Phase" ? phaseLines : lines) << line;
        }
    }
    lines << phaseLines;
    for (const QString &line : lines) {
        if (failed) {
            break;
        }
        const QString body = line.mid(2);
        const QString mode = lineParam(body, "Mode");
        const QString zones = lineParam(body, "TriggerZones");
        if (!zones.isEmpty() && !zones.contains("Battlefield")) {
            continue; // a trigger of the graveyard, hand, command zone: not one the card has in play
        }
        const QString key = mode + "|" + body;
        if (seenModes.contains(key)) {
            continue;
        }
        seenModes.insert(key);
        if (!findNamed(0, card, {ZoneNames::TABLE})) {
            result.triggersUnexercised << "unexercised " + mode + " (probed card left the battlefield)";
            continue;
        }
        // Parameters the probe can honour; anything else that narrows the trigger makes it a skip.
        static const QStringList judged = {
            "Mode",   "ValidCard",   "ValidCards", "ValidPlayer", "ValidActivatingPlayer",
            "Origin", "Destination", "Phase"};
        QStringList narrowing;
        for (const QString &part : body.split('|')) {
            const QString k = part.trimmed().section("$", 0, 0).trimmed();
            if (k.isEmpty() || judged.contains(k)) {
                continue;
            }
            static const QRegularExpression narrows(
                "^(IsPresent\\w*|Present\\w*|CheckSVar\\w*|Condition\\w*|Metalcraft|Threshold|Delirium|Revolt|"
                "DayTime|Unless\\w*|"
                "Alone|FirstTime|NotFirstTime|ActivationNumber|NumberTurnActivations|ValidSource|ValidTarget|"
                "ValidCause|ValidDefender|Attacked\\w*|Relative\\w*|Secondary|OnlyDuringYourTurn|PlayerTurn|"
                "OpponentTurn|"
                "TurnCount|LifeTotal\\w*|ValidAmount|CounterType|Amount\\w*|Static\\w*|NoResolvingCheck|Cycle\\w*|"
                "FirstCombat|Zone\\w*|Spell\\w*|Cause\\w*|CastSA\\w*|Number\\w*|Check\\w*|Max\\w*|Min\\w*|"
                "Result\\w*|Defined\\w*)$");
            if (narrows.match(k).hasMatch()) {
                narrowing << k;
            }
        }
        const QString shortDesc =
            QString("%1 %2")
                .arg(mode, lineParam(body, "ValidCard") + lineParam(body, "ValidCards") +
                               lineParam(body, "ValidPlayer") + lineParam(body, "ValidActivatingPlayer") +
                               lineParam(body, "Phase"))
                .trimmed();
        if (!narrowing.isEmpty()) {
            result.triggersUnexercised << "unexercised " + mode + ": conditional (" + narrowing.join(",") + ")";
            continue;
        }
        const QString validCard = lineParam(body, "ValidCard") + lineParam(body, "ValidCards");
        const QString validPlayer = lineParam(body, "ValidPlayer") + lineParam(body, "ValidActivatingPlayer");
        const QString origin = lineParam(body, "Origin");
        const QString dest = lineParam(body, "Destination");

        QList<EventVariant> variants;
        bool cardFilter = true; // validCard applies to the variant (token/creature/controller)
        bool spell = false;
        const auto addEnter = [&](bool wantToken) {
            for (int seat : {0, 1}) {
                EventVariant v;
                v.seat = seat;
                v.token = wantToken;
                v.label =
                    QString("%1 %2 enters").arg(seat ? "opponent's" : "own", wantToken ? "token" : "Grizzly Bears");
                v.run = [this, seat, wantToken]() { return wantToken ? makeTokens(seat, 1) : enterCreature(seat); };
                variants << v;
            }
            for (int seat : {0, 1}) {
                EventVariant v;
                v.seat = seat;
                v.token = wantToken;
                v.label = QString("two %1 at once for %2")
                              .arg(wantToken ? "tokens" : "creatures", seat ? "the opponent" : "you");
                if (!wantToken) {
                    continue;
                }
                v.run = [this, seat]() { return makeTokens(seat, 2); };
                variants << v;
            }
        };
        const auto addPlayer = [&](const QString &what, std::function<bool(int)> fn) {
            for (int seat : {0, 1}) {
                EventVariant v;
                v.seat = seat;
                v.creature = false;
                v.label = QString("%1 for %2").arg(what, seat ? "the opponent" : "you");
                v.run = [fn, seat]() { return fn(seat); };
                variants << v;
            }
        };
        if (mode == "ChangesZone" || mode == "ChangesZoneAll") {
            if (dest == "Battlefield" &&
                (origin.isEmpty() || origin == "Any" || origin == "Stack" || origin == "Hand")) {
                addEnter(false);
                addEnter(true);
            } else if (origin == "Battlefield" && dest == "Graveyard") {
                for (int seat : {0, 1}) {
                    EventVariant v;
                    v.seat = seat;
                    v.label = QString("%1 Grizzly Bears dies").arg(seat ? "opponent's" : "own");
                    v.run = [this, seat]() { return killBears(seat); };
                    variants << v;
                }
            } else {
                result.triggersUnexercised << "unexercised " + mode + ": Origin " + origin + " Destination " + dest;
                continue;
            }
        } else if (mode == "TokenCreated") {
            addEnter(true);
        } else if (mode == "SpellCast") {
            spell = true;
            for (int seat : {0, 1}) {
                for (bool inst : {true, false}) {
                    EventVariant v;
                    v.seat = seat;
                    v.spellInstant = inst;
                    v.label = QString("%1 casts %2")
                                  .arg(seat ? "the opponent" : "you", inst ? "Lightning Bolt" : "Grizzly Bears");
                    v.run = [this, seat, inst]() { return inst ? castBoltFor(seat) : enterCreature(seat); };
                    variants << v;
                }
            }
        } else if (mode == "Phase") {
            const QStringList phases = lineParam(body, "Phase").split(',');
            int ph = -1;
            for (const QString &p : phases) {
                ph = ph < 0 ? phaseOfName(p) : ph;
            }
            if (ph < 0 || validPlayer.contains("Opponent") || validPlayer.contains("Player.Other")) {
                result.triggersUnexercised << "unexercised Phase " + lineParam(body, "Phase") +
                                                  ": the step is not on the probing player's turn";
                continue;
            }
            EventVariant v;
            v.seat = 0;
            v.creature = false;
            v.label = "your " + lineParam(body, "Phase");
            v.run = [this, ph]() {
                // Each step is offered once per turn: one already passed this turn comes round again on the next
                // turn of the probing player, after the other seats' turns.
                if (ph <= game->turn().getActivePhase()) {
                    for (int k = 0; k < SEATS && !failed; ++k) {
                        passTurn();
                        resolveStack();
                        if (game->turn().getActivePlayer() == 0) {
                            break;
                        }
                    }
                    if (game->turn().getActivePlayer() != 0) {
                        return false;
                    }
                }
                newPhase(ph);
                return true;
            };
            variants << v;
            cardFilter = false;
        } else if (mode == "Drawn") {
            addPlayer("draws a card", [this](int seat) {
                GameCommand g;
                g.MutableExtension(Command_DrawCards::ext)->set_number(1);
                return send(seat, g, "draw for the trigger probe") == Response::RespOk;
            });
        } else if (mode == "LifeGained" || mode == "LifeLost") {
            const int delta = mode == "LifeGained" ? 1 : -1;
            addPlayer(mode == "LifeGained" ? "gains life" : "loses life", [this, delta](int seat) {
                GameCommand g;
                auto *cmd = g.MutableExtension(Command_SetCounter::ext);
                cmd->set_counter_id(0);
                cmd->set_value(life(seat) + delta);
                return send(seat, g, "set life for the trigger probe") == Response::RespOk;
            });
        } else if (mode == "DamageDone" || mode == "DamageDoneOnce") {
            addPlayer("Lightning Bolt is cast", [this](int seat) { return castBoltFor(seat); });
        } else if (mode == "CounterAdded" || mode == "CounterAddedOnce") {
            for (bool onSelf : {true, false}) {
                EventVariant v;
                v.seat = 0;
                v.label = onSelf ? "a +1/+1 counter on the probed card" : "a +1/+1 counter on Grizzly Bears";
                v.run = [this, card, onSelf]() {
                    Server_Card *t = findNamed(0, onSelf ? card : QString("Grizzly Bears"), {ZoneNames::TABLE});
                    if (!t) {
                        return false;
                    }
                    GameCommand g;
                    auto *cmd = g.MutableExtension(Command_SetCardCounter::ext);
                    cmd->set_zone(ZoneNames::TABLE);
                    cmd->set_card_id(t->getId());
                    cmd->set_counter_type("+1/+1");
                    cmd->set_counter_value(t->getCounters().value(t->counterIdForType(QStringLiteral("+1/+1")), 0) + 1);
                    return send(0, g, "counter for the trigger probe") == Response::RespOk;
                };
                variants << v;
            }
        } else {
            result.triggersUnexercised << "unexercised " + mode;
            continue;
        }
        // Variants the Valid filters accept; a filter the probe cannot judge skips the trigger.
        QList<EventVariant> usable;
        bool judgeable = true;
        for (const EventVariant &v : variants) {
            const int c = cardFilter && mode != "SpellCast" ? filterAccepts(validCard, v, false) : 1;
            const int s = mode == "SpellCast" ? filterAccepts(validCard, v, true) : 1;
            const int p = filterAccepts(validPlayer, v, false);
            if (c < 0 || s < 0 || p < 0) {
                judgeable = false;
                break;
            }
            if (c && s && p) {
                usable << v;
            }
        }
        Q_UNUSED(spell);
        if (!judgeable || usable.isEmpty()) {
            result.triggersUnexercised << "unexercised " + shortDesc +
                                              (judgeable ? ": no variant passes the filter"
                                                         : ": filter the probe cannot judge");
            continue;
        }
        bool fired = false;
        bool anyRan = false;
        for (const EventVariant &v : usable) {
            bool ran = false;
            const bool seen = tryVariant(card, v, &ran);
            anyRan = anyRan || ran;
            if (failed) {
                return;
            }
            if (ran && seen) {
                fired = true;
                result.triggersFired << mode;
                break;
            }
        }
        if (!fired && anyRan) {
            const QString detail = QString("%1: not offered after %2").arg(shortDesc, usable.last().label);
            result.triggersSilent << detail;
            probeFinding("trigger_silent", detail);
        } else if (!fired) {
            result.triggersUnexercised << "unexercised " + shortDesc + ": no event could be caused";
        }
        if (qEnvironmentVariableIsSet("SIM_TRACE")) {
            std::cerr << "trigger probe " << card.toStdString() << " " << shortDesc.toStdString() << ": fired=" << fired
                      << std::endl;
        }
    }
}

void Sim::classifyProbe()
{
    result.probeCommands = commandLog.mid(qMin(probeCommandsFrom, int(commandLog.size())));
    if (failed) {
        const QString inv = result.invariant;
        result.outcomeDetail = result.error.left(400);
        if (inv == "hang/crash") {
            result.outcome = "crash";
        } else if (inv.startsWith("1")) {
            result.outcome = "hang";
        } else if (inv.startsWith("5")) {
            result.outcome = "undo_mismatch";
        } else if (inv == "setup") {
            result.outcome = "error";
        } else {
            result.outcome = "invariant:" + inv.section(' ', 0, 0);
        }
    } else if (!finding.isEmpty()) {
        result.outcome = finding.section('|', 0, 0);
        result.outcomeDetail = finding.section('|', 1).left(400);
    } else {
        // A refusal at a later step (an ETB or end-step resolve) raises no finding, and a "by hand" refusal comes back
        // with code 11: the command log has both, so it must not read as ok.
        const QString refusal = firstProbeRefusal(result.probeCommands, arrowFromServerList);
        result.outcome = refusal.isEmpty() ? "ok" : "refused";
        result.outcomeDetail = refusal;
    }
}

} // namespace sim
