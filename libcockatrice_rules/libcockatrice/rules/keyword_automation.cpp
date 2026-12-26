// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "keyword_automation.h"

#include "card_script.h"
#include "script_support.h"

#include <QHash>
#include <QSet>

namespace rules
{

namespace
{

using K = KeywordKind;

QList<KeywordAutomation> buildTable()
{
    QList<KeywordAutomation> t;
    const auto add = [&](const char *family, K kind, const char *hint = "") {
        t.append({QString::fromUtf8(family), kind, QString::fromUtf8(hint)});
    };
    // Manual and Partly are only for what the server does not run: a wrong row tells a player to do it a second time.
    // A keyword that runs in some forms only is Read, and checkKeywords gives a reason for the forms it can't read, so
    // those are still reported. A change that makes a keyword run changes its row (keyword_status_test checks this).
    add(R"(Flying)", K::Read);
    add(R"(Trample)", K::Read);
    add(R"(Vigilance)", K::Read);
    add(R"(Haste)", K::Read);
    add(R"(Flash)", K::Read);
    add(R"(Reach)", K::Read);
    add(R"(Menace)", K::Read);
    add(R"(First Strike)", K::Read);
    add(R"(Lifelink)", K::Read);
    add(R"(Deathtouch)", K::Read);
    add(R"(Defender)", K::Read);
    add(R"(Chapter)", K::Read);
    add(R"(Double Strike)", K::Read);
    add(R"(Indestructible)", K::Read);
    add(R"(Hexproof)", K::Read);
    add(R"(Partner)", K::Ignored);
    add(R"(Changeling)", K::Read);
    add(R"(Echo)", K::Read);
    add(R"(StickerSheet)", K::Read);
    add(R"(Protection from black)", K::Read);
    add(R"(Infect)", K::Read);
    add(R"(AlternateAdditionalCost)", K::Read);
    add(R"(You may choose not to untap CARDNAME during your untap step.)", K::Read);
    add(R"(Toxic)", K::Read);
    add(R"(Protection from red)", K::Read);
    add(R"(Bestow)", K::Read);
    add(R"(Fear)", K::Read);
    add(R"(Shadow)", K::Read);
    add(R"(Shroud)", K::Read);
    add(R"(Bushido)", K::Read);
    add(R"(Warp)", K::Read);
    add(R"(Nightbound)", K::Read);
    add(R"(Exalted)", K::Read);
    add(R"(Daybound)", K::Read);
    add(R"(Protection from white)", K::Read);
    add(R"(Mutate)", K::Read);
    add(R"(Entwine)", K::Read);
    add(R"(CARDNAME can't be destroyed by lethal damage unless lethal damage dealt by a single source is marked on it.)",
        K::Read);
    add(R"(Plot)", K::Read);
    add(R"(MayEffectFromOpeningHand)", K::Partly,
        R"(only the begin-the-game-on-the-battlefield form (Leylines) runs; reveal it for an effect at the first upkeep (Chancellors) stays manual)");
    add(R"(Disturb)", K::Read);
    add(R"(Splice)", K::Read);
    add(R"(Horsemanship)", K::Read);
    add(R"(Flanking)", K::Read);
    add(R"(Choose a Background)", K::Ignored);
    add(R"(Delve)", K::Read);
    add(R"(Wither)", K::Read);
    add(R"(Soulshift)", K::Read);
    add(R"(Gift)", K::Read);
    add(R"(Firebending)", K::Read);
    add(R"(Aftermath)", K::Read);
    add(R"(Persist)", K::Read);
    add(R"(Level up)", K::Read);
    add(R"(Improvise)", K::Read);
    add(R"(Encore)", K::Read);
    add(R"(Visit)", K::Manual, R"(attraction deck, roll and visit ability)");
    add(R"(Modular)", K::Read);
    add(R"(Bloodthirst)", K::Read);
    add(R"(Myriad)", K::Read);
    add(R"(Intimidate)", K::Read);
    add(R"(Banding)", K::Read);
    add(R"(Doctor's companion)", K::Ignored);
    add(R"(Dash)", K::Read);
    add(R"(Undying)", K::Read);
    add(R"(Replicate)", K::Read);
    add(R"(Renown)", K::Read);
    add(R"(Evolve)", K::Read);
    add(R"(Split second)", K::Read);
    add(R"(Prototype)", K::Read);
    add(R"(Offspring)", K::Read);
    add(R"(Reflect)", K::Read);
    add(R"(Mentor)", K::Read);
    add(R"(Vanishing)", K::Read);
    add(R"(Strive)", K::Read);
    add(R"(Retrace)", K::Read);
    add(R"(Living Weapon)", K::Read);
    add(R"(Job select)", K::Read);
    add(R"(Specialize)", K::Read);
    add(R"(Protection from blue)", K::Read);
    add(R"(Fuse)", K::Read);
    add(R"(Spend only colored mana on X. No more than one mana of each color may be spent this way.)", K::Read);
    add(R"(Extort)", K::Read);
    add(R"(Teamwork)", K::Read);
    add(R"(As an additional cost to cast creature spells, you may pay any amount of mana. If you do, that creature enters with that many additional +1/+1 counters on it.)",
        K::Read);
    add(R"(Squad)", K::Read);
    add(R"(Fading)", K::Read);
    add(R"(Double team)", K::Read);
    add(R"(Assist)", K::Read);
    add(R"(Umbra armor)", K::Read);
    add(R"(Sunburst)", K::Read);
    add(R"(Rampage)", K::Read);
    add(R"(Hideaway)", K::Read);
    add(R"(Embalm)", K::Read);
    add(R"(Cipher)", K::Read);
    add(R"(Casualty)", K::Manual, R"(pay the extra cost and copy the spell)");
    add(R"(Unleash)", K::Read);
    add(R"(Transmute)", K::Read);
    add(R"(Skulk)", K::Read);
    add(R"(Scavenge)", K::Read);
    add(R"(Hidden agenda)", K::Partly,
        R"(the server picks the secret name (your most numerous creature); turn face up by hand)");
    add(R"(Emerge)", K::Read);
    add(R"(Phasing)", K::Read);
    add(R"(More Than Meets the Eye)", K::Read);
    add(R"(Graft)", K::Read);
    add(R"(For Mirrodin)", K::Read);
    add(R"(CARDNAME must be blocked if able.)", K::Read);
    add(R"(Blitz)", K::Read);
    add(R"(Battle cry)", K::Read);
    add(R"(Annihilator)", K::Read);
    add(R"(Melee)", K::Read);
    add(R"(Eternalize)", K::Read);
    add(R"(Tribute)", K::Read);
    add(R"(Training)", K::Read);
    add(R"(Spectacle)", K::Read);
    add(R"(Riot)", K::Read);
    add(R"(Reinforce)", K::Read);
    add(R"(Protection from green)", K::Read);
    add(R"(MayFlashCost)", K::Read);
    add(R"(Living metal)", K::Read);
    add(R"(Jump-start)", K::Read);
    add(R"(Freerunning)", K::Read);
    add(R"(Enlist)", K::Read);
    add(R"(Conspire)", K::Manual, R"(pay the extra cost and copy the spell)");
    add(R"(Champion)", K::Read);
    add(R"(All creatures able to block CARDNAME do so.)", K::Read);
    add(R"(Surge)", K::Read);
    add(R"(Read ahead)", K::Read);
    add(R"(Ravenous)", K::Read);
    add(R"(MayFlashSac)", K::Manual, R"(work around the refusal; pay the extra mana or sacrifice at clean-up)");
    add(R"(Haunt)", K::Read);
    add(R"(Companion)", K::Read);
    add(R"(Beam me up)", K::Read);
    add(R"(Afterlife)", K::Read);
    add(R"(Afflict)", K::Read);
    add(R"(Ingest)", K::Read);
    add(R"(Increment)", K::Read);
    add(R"(Escalate)", K::Read);
    add(R"(Dethrone)", K::Read);
    add(R"(Amplify)", K::Read);
    add(R"(A deck can have any number of cards named CARDNAME.)", K::Ignored);
    add(R"(Web-slinging)", K::Read);
    add(R"(Provoke)", K::Read);
    add(R"(Storied)", K::Read);
    add(R"(Recover)", K::Read);
    add(R"(Compleated)", K::Read);
    add(R"(Offering)", K::Manual, R"(sacrifice the creature and work out the reduced cost)");
    add(R"(Demonstrate)", K::Manual, R"(make the copies / free casts)");
    add(R"(CARDNAME can't attack or block alone.)", K::Read);
    add(R"(Ripple)", K::Manual, R"(make the copies / free casts)");
    add(R"(Prevent all damage that would be dealt to CARDNAME.)", K::Read);
    add(R"(Paradigm)", K::Manual, R"(exile it / keep it and recast the copy each turn)");
    add(R"(Impending)", K::Read);
    add(R"(Epic)", K::Read);
    add(R"(CARDNAME can't attack alone.)", K::Read);
    add(R"(CARDNAME can be your commander.)", K::Ignored);
    add(R"(DeckLimit)", K::Ignored);
    add(R"(Prevent all combat damage that would be dealt to CARDNAME.)", K::Read);
    add(R"(Gravestorm)", K::Read);
    add(R"(MustBeBlockedByAll)", K::Read);
    add(R"(CARDNAME can't attack or block.)", K::Read);
    add(R"(Your minimum deck size is reduced by five.)", K::Ignored);
    add(R"(Transfigure)", K::Read);
    add(R"(Protection from everything)", K::Read);
    add(R"(Protection from each color)", K::Read);
    add(R"(Prevent all combat damage that would be dealt to and dealt by CARDNAME.)", K::Read);
    add(R"(MayEffectFromOpeningDeck)", K::Manual, R"(reveal or put it into play before turn one and apply the effect)");
    add(R"(Fortify)", K::Read);
    add(R"(Double agenda)", K::Partly, R"(the server picks the secret names; only the first is read by NamedCard)");
    add(R"(Decayed)", K::Read);
    add(R"(CARDNAME must be blocked by two or more creatures if able.)", K::Read);
    add(R"(CARDNAME must be blocked by exactly one creature if able.)", K::Read);
    add(R"(CARDNAME can't block unless at least two other creatures block.)", K::Read);
    add(R"(CARDNAME can't block unless a creature with greater power also blocks.)", K::Read);
    add(R"(CARDNAME can't block alone.)", K::Read);
    add(R"(You may assign CARDNAME's combat damage divided as you choose among defending player and/or any number of creatures they control.)",
        K::Read);
    add(R"(If CARDNAME is unblocked, you may have it assign its combat damage to a creature defending player controls.)",
        K::Read);
    add(R"(CARDNAME can't attack unless at least two other creatures attack.)", K::Read);
    add(R"(CARDNAME can't attack unless a creature with greater power also attacks.)", K::Read);
    add(R"(CARDNAME can't attack unless a black or green creature also attacks.)", K::Read);
    add(R"(Bands with other)", K::Read);
    add(R"(Aura swap)", K::Manual, R"(pay and attach / exchange)");
    add(R"(Your starting hand size is five.)", K::Ignored);
    add(R"(Your deck can't have basic land cards.)", K::Ignored);
    add(R"(Remove CARDNAME from your deck before playing if you're not playing for ante.)", K::Ignored);
    add(R"(CARDNAME can only attack alone.)", K::Read);
    add(R"(While you're searching your library, you may cast CARDNAME from your library.)", K::Partly,
        R"(pay its mana cost by hand; the search offers the cast and puts it on the stack)");
    add(R"(Suspend)", K::Read);
    add(R"(Station)", K::Read);
    add(R"(Madness)", K::Read);
    add(R"(Foretell)", K::Read);
    add(R"(Disguise)", K::Read);
    add(R"(Evoke)", K::Read);
    add(R"(Rebound)", K::Read);
    add(R"(Sneak)", K::Read);
    add(R"(Backup)", K::Read);
    add(R"(Soulbond)", K::Read);
    add(R"(Exploit)", K::Read);
    add(R"(Bargain)", K::Read);
    add(R"(Spree)", K::Read);
    add(R"(Reconfigure)", K::Read);
    add(R"(Miracle)", K::Read);
    add(R"(Awaken)", K::Read);
    add(R"(Prowl)", K::Read);
    add(R"(Tiered)", K::Read);
    add(R"(Undaunted)", K::Read);
    add(R"(Protection)", K::Read);
    add(R"(ETBReplacement)", K::Read);
    return t;
}

QString readableName(const QString &family, const QString &faceName)
{
    static const QHash<QString, QString> internal = {
        {QStringLiteral("AlternateAdditionalCost"), QStringLiteral("An alternative additional cost")},
        {QStringLiteral("MayEffectFromOpeningHand"), QStringLiteral("The opening-hand effect")},
        {QStringLiteral("MayEffectFromOpeningDeck"), QStringLiteral("The opening-deck effect")},
        {QStringLiteral("StickerSheet"), QStringLiteral("Stickers")},
        {QStringLiteral("MayFlashCost"), QStringLiteral("Flash for a cost")},
        {QStringLiteral("MayFlashSac"), QStringLiteral("Flash with a sacrifice")},
    };
    const auto it = internal.constFind(family);
    if (it != internal.constEnd()) {
        return *it;
    }
    QString name = family;
    name.replace(QStringLiteral("CARDNAME"), faceName);
    return name;
}

const KeywordAutomation *findRow(const QString &family)
{
    static const QHash<QString, KeywordAutomation> index = [] {
        QHash<QString, KeywordAutomation> h;
        for (const KeywordAutomation &row : keywordAutomationTable()) {
            h.insert(row.family, row);
        }
        return h;
    }();
    auto it = index.constFind(family);
    if (it == index.constEnd()) {
        // A line without a colon carries its argument after a space: `MustBeBlockedBy Creature.Dalek`.
        const qsizetype space = family.indexOf(QLatin1Char(' '));
        if (space > 0) {
            it = index.constFind(family.left(space));
        }
    }
    return it == index.constEnd() ? nullptr : &*it;
}

} // namespace

const QList<KeywordAutomation> &keywordAutomationTable()
{
    static const QList<KeywordAutomation> table = buildTable();
    return table;
}

const QList<StillManualNote> &stillManualNotes()
{
    // Empty on purpose. Each entry must be checked against the card script and the server code first: a note that
    // is wrong tells a player to do by hand what the server already does.
    static const QList<StillManualNote> notes;
    return notes;
}

const QList<KnownProblem> &knownProblems()
{
    // Empty while no such issue is open. Each row is verified by its issue, and goes when the issue is closed: a stale
    // one tells a player to do by hand what the server does. Card rows are keyed by name;
    // tests/rules/known_problems_test.cpp checks the names against the card data where it is present.
    static const QList<KnownProblem> problems;
    return problems;
}

QString knownProblemSentence(const KnownProblem &problem)
{
    return QStringLiteral("Known problem, see issue #%1: %2.").arg(problem.issue).arg(problem.action);
}

QList<KeywordGap>
knownProblemGaps(const CardFace &face, const FaceSupport &support, const QList<KnownProblem> &problems)
{
    QList<KeywordGap> gaps;
    QSet<QString> seen;
    for (const KnownProblem &problem : problems) {
        bool match = !problem.faceName.isEmpty() && problem.faceName == face.name;
        if (!match && !problem.keywordFamily.isEmpty()) {
            for (const KeywordSupport &line : support.keywordLines) {
                if (line.family == problem.keywordFamily) {
                    match = true;
                    break;
                }
            }
        }
        const QString sentence = knownProblemSentence(problem);
        if (match && !seen.contains(sentence)) {
            seen.insert(sentence);
            gaps.append({QStringLiteral("manual:known"), problem.keywordFamily, sentence});
        }
    }
    return gaps;
}

QList<KeywordGap> keywordGaps(const CardFace &face, const FaceSupport &support, const QList<StillManualNote> &notes)
{
    QList<KeywordGap> gaps;
    QSet<QString> seen;
    for (const KeywordSupport &line : support.keywordLines) {
        if (seen.contains(line.family)) {
            continue;
        }
        const KeywordAutomation *row = findRow(line.family);
        const QString name = readableName(line.family, face.name);
        QString code;
        QString sentence;
        if (row && row->kind == K::Manual) {
            code = QStringLiteral("manual:keyword");
            sentence = QStringLiteral("%1 is not automated: %2.").arg(name, row->hint);
        } else if (row && row->kind == K::Partly) {
            code = QStringLiteral("manual:partly");
            sentence = QStringLiteral("%1 is partly automated: %2.").arg(name, row->hint);
        } else if (row && row->kind == K::Ignored) {
            continue;
        } else if (line.recognised) {
            if (line.parsed) {
                continue;
            }
            code = QStringLiteral("manual:unread");
            sentence = QStringLiteral("%1 on this card can't be read by the server; play it by hand.").arg(name);
        } else if (row && row->kind == K::Read) {
            continue;
        } else {
            code = QStringLiteral("manual:unknown");
            sentence = QStringLiteral("%1 is not automated; play it by hand.").arg(name);
        }
        seen.insert(line.family);
        gaps.append({code, name, sentence});
    }
    for (const StillManualNote &note : notes) {
        if (note.faceName == face.name && !note.sentence.isEmpty()) {
            gaps.append({QStringLiteral("manual:note"), QString(), note.sentence});
        }
    }
    return gaps;
}

} // namespace rules
