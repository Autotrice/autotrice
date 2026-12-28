// Coverage report over a real Forge cardsfolder (docs/forge-rules.md, "Coverage tool").
// Skipped unless FORGE_CARDSFOLDER points at forge-gui/res/cardsfolder. The report goes to
// FORGE_COVERAGE_REPORT if set, else to stdout. FORGE_COVERAGE_OUT=path also writes the
// sole-blocker ranking as Markdown (docs/forge-coverage.md). FORGE_COVERAGE_NAMES=path (one card name per
// line, kept outside the repo) adds a per-name support section to the plain-text report only.

#include <QDate>
#include <QFile>
#include <QHash>
#include <QSet>
#include <QTextStream>
#include <algorithm>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/keyword_automation.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{

QList<QPair<QString, int>> ranked(const QHash<QString, int> &counts)
{
    QList<QPair<QString, int>> list;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        list.append({it.key(), it.value()});
    }
    std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });
    return list;
}

// "api:Tap" -> "Tap", "param:DealDamage.Divided" -> "DealDamage"; other kinds -> "(trigger)", "(static)", ...
QString apiOf(const QString &reason)
{
    if (reason.startsWith(QLatin1String("api:"))) {
        return reason.mid(4);
    }
    if (reason.startsWith(QLatin1String("param:"))) {
        const QString rest = reason.mid(6);
        const qsizetype dot = rest.indexOf(QLatin1Char('.'));
        return dot > 0 ? rest.left(dot) : rest;
    }
    const qsizetype colon = reason.indexOf(QLatin1Char(':'));
    return colon > 0 ? QLatin1Char('(') + reason.left(colon) + QLatin1Char(')') : QStringLiteral("(other)");
}

// Markdown-safe cell text (reasons are short identifiers, but keep pipes out of tables).
QString cell(QString text)
{
    return text.replace(QLatin1Char('|'), QLatin1String("\\|"));
}

QString percent(int part, int whole)
{
    return whole == 0 ? QStringLiteral("-") : QString::number(100.0 * part / whole, 'f', 1) + QLatin1Char('%');
}

// A face is keyword-blocked when the still-manual tables say a keyword is done by hand: a K: line whose
// keywordAutomationTable() row is Manual or Partly, a stillManualNotes() row for the face, or a knownProblems()
// row matching the face or one of its keywords. These come from keywordGaps()/knownProblemGaps(); Ignored
// (deck-building only) and Read rows stay automated. Unrecognised or unparsed K: forms are informational KCOV
// and do not count here, matching the keyword-block.py figure from #4277.
bool hasKeywordGap(const CardFace &face, const FaceSupport &support)
{
    for (const KeywordGap &gap : keywordGaps(face, support)) {
        if (gap.code == QLatin1String("manual:keyword") || gap.code == QLatin1String("manual:partly") ||
            gap.code == QLatin1String("manual:note")) {
            return true;
        }
    }
    return !knownProblemGaps(face, support).isEmpty();
}

struct KeywordHonestTally
{
    int flaggedFaces = 0;     // faces with any keyword gap, whatever tier they are already counted in
    int blockedFullFaces = 0; // fully automated faces (no blocking reason) a keyword gap takes off the honest figure
};

void tallyKeywordHonest(const CardFace &face,
                        const FaceSupport &support,
                        bool fullTierFace,
                        KeywordHonestTally &tally)
{
    if (!hasKeywordGap(face, support)) {
        return;
    }
    ++tally.flaggedFaces;
    if (fullTierFace) {
        ++tally.blockedFullFaces;
    }
}

// The table row a K: family belongs to: the exact family, else the word before the first space
// (`MustBeBlockedBy Creature.Dalek`), as the status text does. Empty when the table has no row.
QString tableFamilyOf(const QString &family, const QSet<QString> &tableFamilies)
{
    if (tableFamilies.contains(family)) {
        return family;
    }
    const qsizetype space = family.indexOf(QLatin1Char(' '));
    if (space > 0 && tableFamilies.contains(family.left(space))) {
        return family.left(space);
    }
    return QString();
}

// "## Keyword status": what keywordAutomationTable(), stillManualNotes() and knownProblems() say, with the number of
// Forge cards (script files) whose script has that K: keyword. Sorted, so the output is the same on every run. Only
// our own short wording goes in: no Oracle text, reminder text or Forge descriptions.
QString keywordStatusMarkdown(const QHash<QString, QSet<QString>> &keywordFiles)
{
    QSet<QString> tableFamilies;
    for (const rules::KeywordAutomation &row : rules::keywordAutomationTable()) {
        tableFamilies.insert(row.family);
    }
    QHash<QString, QSet<QString>> cardsByRow;
    for (auto it = keywordFiles.cbegin(); it != keywordFiles.cend(); ++it) {
        const QString row = tableFamilyOf(it.key(), tableFamilies);
        if (!row.isEmpty()) {
            cardsByRow[row].unite(it.value());
        }
    }
    QList<rules::KeywordAutomation> rows = rules::keywordAutomationTable();
    std::sort(rows.begin(), rows.end(), [](const auto &a, const auto &b) { return a.family < b.family; });
    QList<rules::KnownProblem> problems = rules::knownProblems();
    std::sort(problems.begin(), problems.end(), [](const auto &a, const auto &b) {
        if (a.issue != b.issue) {
            return a.issue < b.issue;
        }
        const QString ka = a.keywordFamily.isEmpty() ? a.faceName : a.keywordFamily;
        const QString kb = b.keywordFamily.isEmpty() ? b.faceName : b.keywordFamily;
        return ka < kb;
    });
    const auto levelName = [](rules::KeywordKind kind) {
        switch (kind) {
            case rules::KeywordKind::Read:
                return QStringLiteral("Read");
            case rules::KeywordKind::Partly:
                return QStringLiteral("Partly");
            case rules::KeywordKind::Manual:
                return QStringLiteral("Manual");
            case rules::KeywordKind::Ignored:
                return QStringLiteral("Ignored");
        }
        return QString();
    };
    int counts[4] = {0, 0, 0, 0};
    for (const rules::KeywordAutomation &row : rows) {
        ++counts[int(row.kind)];
    }
    QString out;
    QTextStream k(&out);
    k << "## Keyword status\n\n"
      << "Legal notice: see [Legal in the README](../README.md#legal).\n\n"
      << "From `keywordAutomationTable()`, `stillManualNotes()` and `knownProblems()` in keyword_automation.cpp. "
      << "Read: the server runs it. Partly: part of it runs. Manual: a player does it by hand. Ignored: deck "
      << "building only. Cards: Forge card scripts with a `K:` line of that keyword. " << rows.size()
      << " keywords: " << counts[int(rules::KeywordKind::Read)] << " Read, " << counts[int(rules::KeywordKind::Partly)]
      << " Partly, " << counts[int(rules::KeywordKind::Manual)] << " Manual, "
      << counts[int(rules::KeywordKind::Ignored)] << " Ignored.\n\n"
      << "| Keyword | Level | Cards | Still done by hand |\n|---|---|---:|---|\n";
    for (const rules::KeywordAutomation &row : rows) {
        QStringList hand;
        if (!row.hint.isEmpty()) {
            hand << row.hint;
        }
        for (const rules::KnownProblem &p : problems) {
            if (p.keywordFamily == row.family) {
                hand << QStringLiteral("known problem, see issue #%1").arg(p.issue);
            }
        }
        k << "| `" << cell(row.family) << "` | " << levelName(row.kind) << " | " << cardsByRow.value(row.family).size()
          << " | " << (hand.isEmpty() ? QStringLiteral("nothing") : cell(hand.join(QStringLiteral("; ")))) << " |\n";
    }
    k << "\n### Still manual\n\n";
    QList<rules::StillManualNote> notes = rules::stillManualNotes();
    std::sort(notes.begin(), notes.end(), [](const auto &a, const auto &b) {
        return a.faceName != b.faceName ? a.faceName < b.faceName : a.sentence < b.sentence;
    });
    if (notes.isEmpty()) {
        k << "No card-specific notes.\n";
    }
    for (const rules::StillManualNote &n : notes) {
        k << "- " << n.faceName << ": " << n.sentence << "\n";
    }
    k << "\n### Known problems\n\n";
    for (const rules::KnownProblem &p : problems) {
        k << "- " << (p.keywordFamily.isEmpty() ? p.faceName : p.keywordFamily) << " (#" << p.issue
          << "): " << rules::knownProblemSentence(p) << "\n";
    }
    k << "\n";
    return out;
}

} // namespace

TEST(ForgeCoverage, Report)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to a Forge cardsfolder to run the coverage report";
    }
    QFile dump(qEnvironmentVariable("FORGE_COVERAGE_DUMP"));
    if (!dump.fileName().isEmpty() && !dump.open(QIODevice::WriteOnly | QIODevice::Text)) {
        ADD_FAILURE() << "failed to open FORGE_COVERAGE_DUMP: " << dump.fileName().toStdString();
    }

    CardScriptLibrary library;
    const int files = library.index(folder);
    ASSERT_GT(files, 0) << "no scripts under " << folder.toStdString();

    int faces = 0, unnamed = 0, vetoed = 0, automated = 0, fullyAutomated = 0, nothingToDo = 0;
    int abilities = 0, abilitiesSupported = 0, spells = 0, spellsSupported = 0;
    int tierFull = 0, tierPartly = 0, tierManual = 0; // no blockers / automated with blockers / nothing automated
    KeywordHonestTally keywordHonest;
    QHash<QString, int> reasons; // each reason counted once per face
    QHash<QString, int> unknownKeys;
    // Faces whose ONLY blocker is that reason, split by where it comes from.
    QHash<QString, int> soleSpell, soleAbility, soleStatic;
    int soleFaces = 0, multiFaces = 0;
    // Cost parsing (docs/forge-rules.md, "Mana and costs"): face ManaCost and every A: Cost$.
    int manaCosts = 0, manaCostsParsed = 0, abilityCosts = 0, abilityCostsParsed = 0, costsV1 = 0;
    QHash<QString, int> costReasons;
    // ValidTgts$ audit (informational): every ValidTgts$ value on abilities and SVar chain links, parsed as a selector.
    int tgtLines = 0, tgtSupported = 0;
    QHash<QString, int> tgtReasons, tgtUnsupportedValues;
    struct ApiTally
    {
        int chains = 0, supported = 0;
        QHash<QString, int> reasons;
    };
    QHash<QString, ApiTally> apiTally; // chains using each API, and what blocks them
    int triggers = 0, triggersSupported = 0;
    QHash<QString, ApiTally> triggerModes; // per Mode$: trigger lines, supported ones, and what blocks them
    QHash<QString, int> triggerParams;     // trigger-param: reasons, each counted once per trigger line
    struct ReplacementTally
    {
        int lines = 0, applied = 0, inert = 0, unsupported = 0;
    };
    QHash<QString, ReplacementTally> replacementTally; // by Event$
    int vetoedOnlyByReplacement = 0, replacementFaces = 0, replacementFacesAutomated = 0;

    // K: lines (KCOV): informational, never part of the automated counts above.
    struct KeywordTally
    {
        int lines = 0, parsed = 0;
        QHash<QString, int> reasons;
    };
    QHash<QString, KeywordTally> keywordTally;  // by family (text before the first ':')
    QHash<QString, QSet<QString>> keywordFiles; // family -> script files with a K: line of it
    int kLines = 0, kRecognised = 0, kParsed = 0, kFaces = 0;
    int rLines = 0, rEntersTapped = 0, rDoesntUntap = 0, rRedirects = 0, rCounterAmounts = 0, rUnsupported = 0;
    int facesUnvetoedByR = 0;    // vetoed before S1 only by R: lines, no longer vetoed
    int facesStillVetoedByR = 0; // still vetoed by an unsupported R: line
    for (const QString &path : library.paths()) {
        const auto script = library.load(path);
        for (const CardFace &face : script->faces) {
            ++faces;
            if (face.name.isEmpty() && face.copyFaceFrom.isEmpty()) {
                ++unnamed;
            }
            for (const QString &key : face.unknownKeys) {
                unknownKeys[key]++;
            }
            if (!face.name.isEmpty() && !face.manaCost.isEmpty()) {
                ++manaCosts;
                const ManaCost c = ManaCost::parse(face.manaCost);
                manaCostsParsed += c.valid ? 1 : 0;
            }
            for (const ScriptAbility &ab : face.abilities) {
                if (!ab.has(QStringLiteral("Cost"))) {
                    continue;
                }
                ++abilityCosts;
                const Cost c = Cost::parse(ab.param(QStringLiteral("Cost")));
                abilityCostsParsed += (c.unknownTokens.isEmpty() && c.mana.valid) ? 1 : 0;
                costsV1 += c.isSupported() ? 1 : 0;
                for (const QString &r : c.unsupportedReasons()) {
                    costReasons[r]++;
                }
            }
            {
                const auto auditTgts = [&](const ScriptAbility &line) {
                    if (!line.isValid() || !line.has(QStringLiteral("ValidTgts"))) {
                        return;
                    }
                    ++tgtLines;
                    const QString value = line.param(QStringLiteral("ValidTgts")).trimmed();
                    // Audit fix (W10-SELECTOR-BLOCKING-AND-AUDIT): ValidTgts$ may name players (`Player`, `Opponent`,
                    // `Player.Opponent`, `Any`). Audit with the same TargetSpec parser targeting uses at runtime, so
                    // player nouns it reads count as supported and every form it refuses still shows as a gap.
                    const TargetSpec spec = TargetSpec::parse(value, true);
                    if (spec.isSupported()) {
                        ++tgtSupported;
                        return;
                    }
                    tgtUnsupportedValues[value]++;
                    for (const QString &r : spec.unsupported) {
                        tgtReasons[r]++;
                    }
                };
                for (const ScriptAbility &ab : face.abilities) {
                    auditTgts(ab);
                }
                for (auto it = face.svars.cbegin(); it != face.svars.cend(); ++it) {
                    if (it.value().contains(QLatin1String("ValidTgts$"))) {
                        auditTgts(ScriptAbility::parse(it.value()));
                    }
                }
            }
            const FaceSupport support = checkSupport(face);
            vetoed += support.vetoed ? 1 : 0;
            vetoedOnlyByReplacement += support.vetoedByReplacement && !support.vetoedByStatic ? 1 : 0;
            if (!face.replacements.isEmpty()) {
                ++replacementFaces;
                replacementFacesAutomated += support.anythingAutomated(face) ? 1 : 0;
            }
            bool hasUnsupportedR = false, hasSupportedR = false;
            for (const ScriptAbility &r : face.replacements) {
                const ReplacementSpec spec = ReplacementSpec::parse(face, r);
                ReplacementTally &t = replacementTally[spec.event];
                ++t.lines;
                (spec.isInert() ? t.inert : spec.isApplied() ? t.applied : t.unsupported)++;
                ++rLines;
                switch (spec.kind) {
                    case ReplacementSpec::SelfEntersTapped:
                        ++rEntersTapped;
                        hasSupportedR = true;
                        break;
                    case ReplacementSpec::SelfDoesntUntap:
                        ++rDoesntUntap;
                        hasSupportedR = true;
                        break;
                    case ReplacementSpec::GraveyardRedirect:
                        ++rRedirects;
                        hasSupportedR = true;
                        break;
                    case ReplacementSpec::MoveBodyLine:
                        ++rRedirects;
                        hasSupportedR = true;
                        break;
                    case ReplacementSpec::UntapPrevention:
                    case ReplacementSpec::UntapCounterRemoval:
                    case ReplacementSpec::DamagePrevention:
                        ++rDoesntUntap;
                        hasSupportedR = true;
                        break;
                    case ReplacementSpec::TokenAmountLine:
                    case ReplacementSpec::CounterAmountLine:
                        ++rCounterAmounts;
                        hasSupportedR = true;
                        break;
                    case ReplacementSpec::Unsupported:
                        ++rUnsupported;
                        hasUnsupportedR = true;
                        break;
                    case ReplacementSpec::Inert:
                        break;
                }
            }
            facesStillVetoedByR += hasUnsupportedR ? 1 : 0;
            // Un-vetoed: has an applied R: line and nothing else vetoes it (every veto reason from here is an R: one
            // only when it starts with "replacement:").
            bool otherVeto = false;
            for (const QString &reason : support.vetoReasons) {
                otherVeto = otherVeto || !reason.startsWith(QLatin1String("replacement:"));
            }
            facesUnvetoedByR += (hasSupportedR && !hasUnsupportedR && !otherVeto) ? 1 : 0;
            automated += support.anythingAutomated(face) ? 1 : 0;
            kFaces += support.keywordLines.isEmpty() ? 0 : 1;
            for (const KeywordSupport &k : support.keywordLines) {
                ++kLines;
                kRecognised += k.recognised ? 1 : 0;
                kParsed += k.parsed ? 1 : 0;
                keywordFiles[k.family].insert(path);
                KeywordTally &t = keywordTally[k.family];
                ++t.lines;
                t.parsed += k.parsed ? 1 : 0;
                for (const QString &r : k.reasons) {
                    t.reasons[r]++;
                }
            }

            bool all = !support.vetoed;
            QSet<QString> seen(support.vetoReasons.cbegin(), support.vetoReasons.cend());
            for (const AbilitySupport &a : support.abilities) {
                ++abilities;
                abilitiesSupported += a.supported ? 1 : 0;
                all = all && a.supported;
                if (a.source.startsWith(QLatin1String("A:"))) {
                    const int index = a.source.mid(2).toInt();
                    if (face.abilities[index].kind == QLatin1String("SP")) {
                        ++spells;
                        spellsSupported += a.supported ? 1 : 0;
                    }
                }
                for (const QString &r : a.reasons) {
                    seen.insert(r);
                }
                if (a.source.startsWith(QLatin1String("T:"))) {
                    ++triggers;
                    triggersSupported += a.supported ? 1 : 0;
                    // ChangesZone is split by what happened: enters, dies, or another zone change.
                    QString mode = a.api;
                    if (a.api == QLatin1String("ChangesZone")) {
                        const auto event = TriggerSpec::parse(face.triggers[a.source.mid(2).toInt()]).event;
                        mode += event == TriggerSpec::Event::Entered ? QStringLiteral(" (enters)")
                                : event == TriggerSpec::Event::Dies  ? QStringLiteral(" (dies)")
                                                                     : QStringLiteral(" (other)");
                    }
                    ApiTally &m = triggerModes[mode];
                    ++m.chains;
                    m.supported += a.supported ? 1 : 0;
                    for (const QString &r : a.reasons) {
                        m.reasons[r]++;
                        if (r.startsWith(QLatin1String("trigger-param:"))) {
                            triggerParams[r]++;
                        }
                    }
                }
                // Per-API tally for the step 2 gate: every API the A: chain uses.
                if (a.source.startsWith(QLatin1String("A:"))) {
                    ScriptAbility link = face.abilities[a.source.mid(2).toInt()];
                    for (int depth = 0; link.isValid() && depth <= 16; ++depth) {
                        ApiTally &t = apiTally[link.api];
                        ++t.chains;
                        t.supported += a.supported ? 1 : 0;
                        if (!a.supported && a.reasons.isEmpty()) {
                            t.reasons[QStringLiteral("face vetoed")]++;
                        }
                        for (const QString &r : a.reasons) {
                            t.reasons[r]++;
                        }
                        const QString sub = link.param(QStringLiteral("SubAbility"));
                        if (sub.isEmpty() || !face.svars.contains(sub)) {
                            break;
                        }
                        link = ScriptAbility::parse(face.svars.value(sub));
                    }
                }
            }
            if (support.abilities.isEmpty() && face.statics.isEmpty() && face.replacements.isEmpty()) {
                ++nothingToDo; // vanilla, or keywords only
            } else if (all) {
                ++fullyAutomated;
            }
            if (seen.isEmpty()) {
                ++tierFull;
            } else if (support.anythingAutomated(face)) {
                ++tierPartly;
            } else {
                ++tierManual;
            }
            tallyKeywordHonest(face, support, seen.isEmpty(), keywordHonest);
            for (const QString &r : seen) {
                reasons[r]++;
            }
            if (dump.isOpen() && !seen.isEmpty()) { // FORGE_COVERAGE_DUMP: one line per face, every blocking reason
                QStringList all(seen.cbegin(), seen.cend());
                all.sort();
                dump.write((face.name + QChar(9) + all.join(QLatin1Char(',')) + QChar(10)).toUtf8());
            }
            if (seen.size() == 1) {
                const QString only = *seen.cbegin();
                ++soleFaces;
                bool inSpell = false, inAbility = false;
                for (const AbilitySupport &a : support.abilities) {
                    if (a.supported || !a.reasons.contains(only)) {
                        continue;
                    }
                    const bool spell = a.source.startsWith(QLatin1String("A:")) &&
                                       face.abilities[a.source.mid(2).toInt()].kind == QLatin1String("SP");
                    (spell ? inSpell : inAbility) = true;
                }
                if (support.vetoReasons.contains(only)) {
                    soleStatic[only]++;
                }
                if (inSpell) {
                    soleSpell[only]++;
                }
                if (inAbility) {
                    soleAbility[only]++;
                }
            } else if (seen.size() > 1) {
                ++multiFaces;
            }
        }
    }

    const int honestFull = tierFull - keywordHonest.blockedFullFaces;
    QString out;
    QTextStream s(&out);
    s << "Forge coverage: " << files << " files, " << faces << " faces (" << unnamed << " without a name)\n";
    s << "Faces with anything automated: " << automated << " (" << percent(automated, faces) << ")\n";
    s << "Honest keyword figure: " << tierFull << " full faces minus " << keywordHonest.blockedFullFaces
      << " keyword-blocked faces (" << keywordHonest.flaggedFaces << " faces flagged, "
      << keywordHonest.blockedFullFaces << " not already blocked) = " << honestFull << " of " << faces << " faces ("
      << percent(honestFull, faces) << ")\n";
    s << "Faces with no abilities, statics or replacements: " << nothingToDo << " (" << percent(nothingToDo, faces)
      << ")\n";
    s << "Faces with abilities, all automated: " << fullyAutomated << " (" << percent(fullyAutomated, faces) << ")\n";
    s << "Faces vetoed by a static or replacement: " << vetoed << " (" << percent(vetoed, faces) << ")\n";
    s << "Replacements (R: lines): " << rLines << " total, " << rEntersTapped << " self enters tapped, " << rDoesntUntap
      << " self doesn't untap, " << rRedirects << " graveyard redirects, " << rCounterAmounts << " counter amounts, "
      << rUnsupported << " unsupported (conditional, global and the rest)\n";
    s << "Faces un-vetoed by supported replacements: " << facesUnvetoedByR
      << "; faces still vetoed by an R: line: " << facesStillVetoedByR << "\n";
    s << "Abilities supported: " << abilitiesSupported << " / " << abilities << " ("
      << percent(abilitiesSupported, abilities) << ")\n";
    s << "Spell abilities (SP$) supported: " << spellsSupported << " / " << spells << " ("
      << percent(spellsSupported, spells) << ")\n";
    s << "(Upper bound: ValidTgts$ values do not veto an ability; the informational audit below counts the ones the "
         "selector parser cannot read. ValidCards$ is checked.)\n";
    s << "ValidTgts$ audit (informational, does not change any count above): " << tgtSupported << " / " << tgtLines
      << " values parse as supported selectors (" << percent(tgtSupported, tgtLines) << "); "
      << (tgtLines - tgtSupported) << " do not\n";
    for (const auto &[reason, count] : ranked(tgtReasons).mid(0, 15)) {
        s << "  " << count << "\t" << reason << "\n";
    }
    s << "Top unsupported ValidTgts$ values:\n";
    for (const auto &[value, count] : ranked(tgtUnsupportedValues).mid(0, 10)) {
        s << "  " << count << "\t" << value << "\n";
    }
    s << "\nWhitelisted APIs (A: chains that use them; supported; top blockers):\n";
    for (const char *api :
         {"Draw", "GainLife", "LoseLife", "DestroyAll", "Destroy", "ChangeZone", "DealDamage", "Token"}) {
        const ApiTally t = apiTally.value(QString::fromLatin1(api));
        s << "  " << api << ": " << t.supported << " / " << t.chains << " (" << percent(t.supported, t.chains) << ")";
        const auto top = ranked(t.reasons);
        for (int i = 0; i < std::min<qsizetype>(top.size(), 3); ++i) {
            s << (i == 0 ? "  -- " : ", ") << top[i].first << " " << top[i].second;
        }
        s << "\n";
    }
    s << "\nTriggers (T: lines; offered to the controller as stack tokens): " << triggersSupported << " / " << triggers
      << " supported (" << percent(triggersSupported, triggers) << ")\n";
    {
        QList<std::pair<QString, int>> modes;
        for (auto it = triggerModes.cbegin(); it != triggerModes.cend(); ++it) {
            modes.append({it.key(), it.value().chains});
        }
        std::sort(modes.begin(), modes.end(), [](const auto &x, const auto &y) { return x.second > y.second; });
        for (int i = 0; i < std::min<qsizetype>(modes.size(), 12); ++i) {
            const ApiTally &m = triggerModes[modes[i].first];
            s << "  " << modes[i].first << ": " << m.supported << " / " << m.chains << "\n";
        }
    }
    s << "Top trigger-param blockers:\n";
    const auto topParams = ranked(triggerParams);
    for (int i = 0; i < std::min<qsizetype>(topParams.size(), 6); ++i) {
        s << "  " << topParams[i].second << "\t" << topParams[i].first << "\n";
    }
    s << "\nCost parsing: " << manaCostsParsed << " / " << manaCosts << " face ManaCost: lines parse ("
      << percent(manaCostsParsed, manaCosts) << "), " << abilityCostsParsed << " / " << abilityCosts
      << " A: Cost$ values parse (" << percent(abilityCostsParsed, abilityCosts) << "); " << costsV1
      << " ability costs payable by v1\n"
      << "Cost$ v1 payability gap (informational, never vetoes an ability): " << (abilityCosts - costsV1) << " of "
      << abilityCosts << " A: Cost$ lines are not payable by v1; reasons, by lines:\n";
    for (const auto &[reason, count] : ranked(costReasons)) {
        s << "  " << count << "\t" << reason << "\n";
    }
    s << "\nReplacement (R:) lines by Event$ (total / applied / inert / unsupported):\n";
    QHash<QString, int> byLines;
    ReplacementTally all;
    for (auto it = replacementTally.cbegin(); it != replacementTally.cend(); ++it) {
        byLines[it.key()] = it.value().lines;
        all.lines += it.value().lines;
        all.applied += it.value().applied;
        all.inert += it.value().inert;
        all.unsupported += it.value().unsupported;
    }
    s << "  all: " << all.lines << " / " << all.applied << " / " << all.inert << " / " << all.unsupported << "\n";
    for (const auto &[event, lines] : ranked(byLines)) {
        const ReplacementTally &t = replacementTally[event];
        s << "  " << event << ": " << lines << " / " << t.applied << " / " << t.inert << " / " << t.unsupported << "\n";
    }
    s << "Faces vetoed only by R: lines: " << vetoedOnlyByReplacement << "\n";
    s << "Faces with R: lines that are not vetoed and have something automated: " << replacementFacesAutomated << " / "
      << replacementFaces << "\n";
    s << "\nBlocking reasons, by number of faces they appear on:\n";
    const auto list = ranked(reasons);
    for (int i = 0; i < std::min<qsizetype>(list.size(), 80); ++i) {
        s << "  " << list[i].second << "\t" << list[i].first << "\n";
    }
    // K: lines. Families with a spec parser come first, then the most common others.
    QString kmd;
    {
        QTextStream k(&kmd);
        k << "## Keyword lines (`K:`)\n\n"
          << kLines << " `K:` lines on " << kFaces << " faces; " << kRecognised << " have a spec parser, " << kParsed
          << " of those parse completely. Informational: these never veto a face or count toward the "
          << "automated totals.\n\n"
          << "| Lines | Parsed | Keyword | Parser reasons |\n|---:|---:|---|---|\n";
        QHash<QString, int> keywordLines;
        for (auto it = keywordTally.cbegin(); it != keywordTally.cend(); ++it) {
            keywordLines[it.key()] = it.value().lines;
        }
        QSet<QString> parserFamilies;
        for (auto it = keywordTally.cbegin(); it != keywordTally.cend(); ++it) {
            if (it.value().parsed != 0 || !it.value().reasons.isEmpty()) {
                parserFamilies.insert(it.key());
            }
        }
        // Families the engine runs through keywordAutomationTable() but that have no spec parser: show the table
        // status instead of the parser columns.
        QSet<QString> tableOnly;
        const auto tableOnlyRows = rules::tableOnlyRows(keywordLines, parserFamilies);
        for (const auto &r : tableOnlyRows) {
            tableOnly.insert(r.family);
        }
        int others = 0, otherLines = 0;
        for (const auto &[family, lines] : ranked(keywordLines)) {
            const KeywordTally &t = keywordTally[family];
            if (t.parsed == 0 && t.reasons.isEmpty()) {
                if (tableOnly.contains(family)) {
                    continue;
                }
                ++others;
                otherLines += lines;
                continue;
            }
            k << "| " << lines << " | " << t.parsed << " | `" << cell(family) << "` | ";
            const auto rs = ranked(t.reasons);
            for (int j = 0; j < std::min<qsizetype>(rs.size(), 4); ++j) {
                k << (j ? ", " : "") << "`" << cell(rs[j].first) << "` " << rs[j].second;
            }
            k << " |\n";
        }
        k << "\n### Keywords the engine runs without a spec parser\n\n"
          << "Rows of `keywordAutomationTable()`; the level is that table's status.\n\n"
          << "| Lines | Level | Keyword | Table row |\n|---:|---|---|---|\n";
        for (const auto &r : tableOnlyRows) {
            k << "| " << r.lines << " | " << r.level << " | `" << cell(r.family) << "` | `" << cell(r.tableFamily)
              << "` |\n";
        }
        k << "\n" << otherLines << " further `K:` lines (" << others << " keyword names) have no spec parser yet.\n\n";
        k << "### Top 25 keyword names without a spec parser\n\n| Lines | Keyword |\n|---:|---|\n";
        int shown = 0;
        for (const auto &[family, lines] : ranked(keywordLines)) { // K: names only, never R: Event$ names
            const KeywordTally &t = keywordTally[family];
            if ((t.parsed == 0 && t.reasons.isEmpty()) && !tableOnly.contains(family) && shown < 25) {
                k << "| " << lines << " | `" << cell(family) << "` |\n";
                ++shown;
            }
        }
        k << "\n";
    }
    s << "\n" << kmd;

    // Per-name support for a names file (one card name per line), so plans can be gated on facts.
    const QString namesPath = qEnvironmentVariable("FORGE_COVERAGE_NAMES");
    if (!namesPath.isEmpty()) {
        QFile names(namesPath);
        ASSERT_TRUE(names.open(QIODevice::ReadOnly | QIODevice::Text)) << "cannot read FORGE_COVERAGE_NAMES";
        int found = 0, missing = 0, namesAutomated = 0;
        QString lines;
        QTextStream n(&lines);
        while (!names.atEnd()) {
            const QString name = QString::fromUtf8(names.readLine()).trimmed();
            if (name.isEmpty() || name.startsWith(QLatin1Char('#'))) {
                continue;
            }
            const auto lookup = library.find(name);
            if (!lookup) {
                ++missing;
                n << "  " << name << ": not found\n";
                continue;
            }
            ++found;
            for (int fi = 0; fi < lookup.script->faces.size(); ++fi) {
                if (lookup.face >= 0 && fi != lookup.face) {
                    continue;
                }
                const CardFace &face = lookup.script->faces[fi];
                const FaceSupport support = checkSupport(face);
                const bool isAutomated = support.anythingAutomated(face);
                namesAutomated += isAutomated ? 1 : 0;
                n << "  " << face.name << ": " << (isAutomated ? "automated" : "manual")
                  << (support.vetoed ? " (vetoed)" : "");
                QStringList why = support.vetoReasons;
                for (const AbilitySupport &a : support.abilities) {
                    why += a.reasons;
                }
                why.removeDuplicates();
                if (!why.isEmpty()) {
                    n << "; blockers: " << why.join(QLatin1String(", "));
                }
                QStringList ks;
                for (const KeywordSupport &k : support.keywordLines) {
                    if (k.recognised) {
                        ks << k.family + (k.parsed ? QString()
                                                   : QStringLiteral(" [") + k.reasons.join(QLatin1Char(',')) +
                                                         QLatin1Char(']'));
                    }
                }
                if (!ks.isEmpty()) {
                    n << "; K: " << ks.join(QLatin1String(", "));
                }
                n << "\n";
            }
        }
        s << "Names file: " << found << " found, " << missing << " not found, " << namesAutomated
          << " faces with anything automated\n"
          << lines << "\n";
    }

    s << "\nUnknown line keys:\n";
    for (const auto &[key, count] : ranked(unknownKeys)) {
        s << "  " << count << "\t" << key << "\n";
    }

    // Sole-blocker ranking: faces that one fix would unblock.
    constexpr int topN = 40;
    struct Section
    {
        const char *title;
        const QHash<QString, int> *counts;
    };
    const Section sections[] = {
        {"Spells (SP$ abilities)", &soleSpell},
        {"Activated abilities and triggers (A: non-SP, T:)", &soleAbility},
        {"Statics and replacements (whole face vetoed)", &soleStatic},
    };
    QString md;
    QTextStream m(&md);
    m << "## Sole blockers\n\n";
    m << soleFaces << " faces have exactly one blocking reason (fixing it automates the face); " << multiFaces
      << " have two or more. A reason is counted once per face. Counts only, no card names.\n\n";
    for (const Section &sec : sections) {
        const auto top = ranked(*sec.counts);
        m << "### Top " << topN << ": " << sec.title << "\n\n| Faces | Reason |\n|---:|---|\n";
        for (int i = 0; i < std::min<qsizetype>(top.size(), topN); ++i) {
            m << "| " << top[i].second << " | `" << cell(top[i].first) << "` |\n";
        }
        m << "\n";
    }
    m << "### Sole blockers grouped by effect API\n\n"
      << "Spells, abilities, triggers and statics combined; grouped by the API named in the reason.\n\n"
      << "| Faces | API | Reasons |\n|---:|---|---|\n";
    QHash<QString, int> apiTotal;
    QHash<QString, QHash<QString, int>> apiReasons;
    for (const Section &sec : sections) {
        for (auto it = sec.counts->cbegin(); it != sec.counts->cend(); ++it) {
            apiTotal[apiOf(it.key())] += it.value();
            apiReasons[apiOf(it.key())][it.key()] += it.value();
        }
    }
    const auto apiList = ranked(apiTotal);
    for (int i = 0; i < std::min<qsizetype>(apiList.size(), topN); ++i) {
        m << "| " << apiList[i].second << " | `" << cell(apiList[i].first) << "` | ";
        const auto rs = ranked(apiReasons.value(apiList[i].first));
        for (int j = 0; j < std::min<qsizetype>(rs.size(), 3); ++j) {
            m << (j ? ", " : "") << "`" << cell(rs[j].first) << "` " << rs[j].second;
        }
        m << " |\n";
    }
    m << "\n";
    s << "\n" << md;

    QString topReasons, topList;
    {
        QTextStream tr(&topReasons), tl(&topList);
        const auto topAll = ranked(reasons);
        for (int i = 0; i < std::min<qsizetype>(topAll.size(), 25); ++i) {
            tr << "| " << topAll[i].second << " | `" << cell(topAll[i].first) << "` |\n";
            tl << topAll[i].second << "  " << topAll[i].first << "\n";
        }
    }
    const QString mdPath = qEnvironmentVariable("FORGE_COVERAGE_OUT");
    if (!mdPath.isEmpty()) {
        QFile mdFile(mdPath);
        ASSERT_TRUE(mdFile.open(QIODevice::WriteOnly | QIODevice::Text));
        QTextStream f(&mdFile);
        f << "Generated " << QDate::currentDate().toString(Qt::ISODate) << " from develop "
          << qEnvironmentVariable("FORGE_COVERAGE_SHA", QStringLiteral("unknown")) << " (FORGE_COVERAGE_SHA)"
          << " against the Forge cardsfolder. Regenerate with FORGE_CARDSFOLDER, FORGE_COVERAGE_SHA and"
          << " FORGE_COVERAGE_OUT=docs/forge-coverage.md set, running forge_coverage_test.\n\n"
          << "## Totals\n\n"
          << "- Fully automated (no blocking reason; includes faces with nothing to do): " << tierFull << " ("
          << percent(tierFull, faces) << ")\n"
          << "- Partly automated (something automated, something blocked): " << tierPartly << " ("
          << percent(tierPartly, faces) << ")\n"
          << "- Manual (nothing automated, something blocked): " << tierManual << " (" << percent(tierManual, faces)
          << ")\n"
          << "- Honest keyword figure: " << tierFull << " full faces minus " << keywordHonest.blockedFullFaces
          << " keyword-blocked faces (" << keywordHonest.flaggedFaces << " faces flagged, "
          << keywordHonest.blockedFullFaces << " not already blocked) = " << honestFull << " of " << faces
          << " faces (" << percent(honestFull, faces) << ")\n"
          << "- Files: " << files << ", faces: " << faces << "\n"
          << "- Faces with anything automated: " << automated << " (" << percent(automated, faces) << ")\n"
          << "- Faces with no abilities, statics or replacements: " << nothingToDo << " ("
          << percent(nothingToDo, faces) << ")\n"
          << "- Faces with abilities, all automated: " << fullyAutomated << " (" << percent(fullyAutomated, faces)
          << ")\n"
          << "- Faces vetoed by a static or replacement: " << vetoed << " (" << percent(vetoed, faces) << ")\n"
          << "- Abilities supported: " << abilitiesSupported << " / " << abilities << " ("
          << percent(abilitiesSupported, abilities) << ")\n"
          << "- Spell abilities (SP$) supported: " << spellsSupported << " / " << spells << " ("
          << percent(spellsSupported, spells) << ")\n\n"
          << "## Top 25 refusal reasons by card face\n\n"
          << "Every blocking reason counted once per face, whether or not it is the only one. These drive the next "
             "slices.\n\n"
          << "| Faces | Reason |\n|---:|---|\n"
          << topReasons << "\n"
          << md << kmd << keywordStatusMarkdown(keywordFiles);
    }
    const QString topPath = qEnvironmentVariable("FORGE_COVERAGE_TOP");
    if (!topPath.isEmpty()) {
        QFile topFile(topPath);
        ASSERT_TRUE(topFile.open(QIODevice::WriteOnly | QIODevice::Text));
        QTextStream t(&topFile);
        t << "# Coverage blockers: top 25 refusal reasons by card face\n\n"
          << "Generated " << QDate::currentDate().toString(Qt::ISODate) << " from develop "
          << qEnvironmentVariable("FORGE_COVERAGE_SHA", QStringLiteral("unknown")) << "\n\n"
          << topList;
    }

    const QString reportPath = qEnvironmentVariable("FORGE_COVERAGE_REPORT");
    if (reportPath.isEmpty()) {
        std::cout << out.toStdString();
    } else {
        QFile file(reportPath);
        ASSERT_TRUE(file.open(QIODevice::WriteOnly | QIODevice::Text));
        file.write(out.toUtf8());
    }
    EXPECT_EQ(unnamed, 0);
}

TEST(ForgeCoverage, HonestKeywordFigureTakesOffManualKeywordFace)
{
    CardScriptLibrary library;
    // One face whose only blocker is a keyword whose table entry is not automated (Visit is Manual).
    library.addScript("visit", "Name:Test Visit\nManaCost:1\nTypes:Enchantment\nK:Visit\n");
    // Ignored (deck building only) and Read rows stay automated.
    library.addScript("partner", "Name:Test Partner\nManaCost:1\nTypes:Creature Human\nPT:1/1\nK:Partner\n");
    library.addScript("flyer", "Name:Test Flyer\nManaCost:1 U\nTypes:Creature Bird\nPT:1/1\nK:Flying\n");

    int faces = 0, fullTier = 0;
    KeywordHonestTally tally;
    for (const QString &path : library.paths()) {
        const auto script = library.load(path);
        for (const CardFace &face : script->faces) {
            ++faces;
            const FaceSupport support = checkSupport(face);
            QSet<QString> blockers(support.vetoReasons.cbegin(), support.vetoReasons.cend());
            for (const AbilitySupport &ability : support.abilities) {
                for (const QString &reason : ability.reasons) {
                    blockers.insert(reason);
                }
            }
            const bool fullFace = blockers.isEmpty();
            fullTier += fullFace ? 1 : 0;
            tallyKeywordHonest(face, support, fullFace, tally);
        }
    }
    EXPECT_EQ(faces, 3);
    EXPECT_EQ(fullTier, 3); // the full figure counts all three
    EXPECT_EQ(tally.flaggedFaces, 1);
    EXPECT_EQ(tally.blockedFullFaces, 1);
    EXPECT_EQ(fullTier - tally.blockedFullFaces, 2); // the honest figure takes only the Visit face off
}
