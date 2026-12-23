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
    // Generated from keyword-audit.txt: MISSING -> Manual, PARTLY -> Partly, WORKS -> Read, DECKONLY -> Ignored.
    // UNSURE rows are left out (they fall to "is not automated"). A slice that makes a keyword run changes its row.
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
    add(R"(Echo)", K::Manual, R"(pay the echo cost or sacrifice at the next upkeep)");
    add(R"(StickerSheet)", K::Manual, R"(everything about stickers)");
    add(R"(Protection from black)", K::Read);
    add(R"(Infect)", K::Partly, R"(send combat damage to creatures by hand as -1/-1 counters)");
    add(R"(AlternateAdditionalCost)", K::Manual, R"(sacrifice/discard/etc. or pay the extra mana; the server does not remind them)");
    add(R"(You may choose not to untap CARDNAME during your untap step.)", K::Manual, R"(tap it again after the server has untapped it)");
    add(R"(Toxic)", K::Read);
    add(R"(Protection from red)", K::Read);
    add(R"(Bestow)", K::Manual, R"(pay bestow, attach, make it an Aura and a creature again when the host leaves)");
    add(R"(Fear)", K::Read);
    add(R"(Shadow)", K::Read);
    add(R"(Shroud)", K::Read);
    add(R"(Bushido)", K::Manual, R"(add +N/+N when it blocks / is blocked)");
    add(R"(Warp)", K::Manual, R"(pay the warp cost, exile at end step, recast from exile)");
    add(R"(Nightbound)", K::Manual, R"(set day or night, watch spells cast per turn, transform the cards)");
    add(R"(Exalted)", K::Manual, R"(+1/+1 for each exalted when one creature attacks alone)");
    add(R"(Daybound)", K::Manual, R"(set day or night, watch spells cast per turn, transform the cards)");
    add(R"(Protection from white)", K::Read);
    add(R"(Mutate)", K::Manual, R"(pay, merge, fire the mutate triggers)");
    add(R"(Entwine)", K::Manual, R"(pay the extra cost per mode/target and resolve the extra part)");
    add(R"(Plot)", K::Manual, R"(pay the plot cost, exile, cast free on a later turn)");
    add(R"(MayEffectFromOpeningHand)", K::Manual, R"(reveal or put it into play before turn one and apply the effect)");
    add(R"(Disturb)", K::Manual, R"(cast the back face from the graveyard for the disturb cost, exile it when it would leave to the graveyard)");
    add(R"(Splice)", K::Manual, R"(reveal, pay and add the text)");
    add(R"(Horsemanship)", K::Read);
    add(R"(Flanking)", K::Manual, R"(-1/-1 on each blocker without flanking)");
    add(R"(Choose a Background)", K::Ignored);
    add(R"(Delve)", K::Partly, R"(work out the reduction, exile / tap / sacrifice, and pay by hand)");
    add(R"(Wither)", K::Partly, R"(send combat damage to creatures by hand as -1/-1 counters)");
    add(R"(Soulshift)", K::Manual, R"(return a Spirit from the graveyard on death)");
    add(R"(Gift)", K::Read);
    add(R"(Firebending)", K::Manual, R"(add the red mana on attack and keep it until end of combat)");
    add(R"(Aftermath)", K::Manual, R"(cast the second half from the graveyard, then exile it)");
    add(R"(Persist)", K::Manual, R"(return it on death with the counter, if it had none)");
    add(R"(Level up)", K::Partly, R"(pay the level up cost and add the LEVEL counter)");
    add(R"(Improvise)", K::Partly, R"(work out the reduction, exile / tap / sacrifice, and pay by hand)");
    add(R"(Encore)", K::Manual, R"(pay, exile, make the attacking tokens, sacrifice them)");
    add(R"(Visit)", K::Manual, R"(attraction deck, roll and visit ability)");
    add(R"(Modular)", K::Manual, R"(add the counters on entering, move them on death)");
    add(R"(Bloodthirst)", K::Manual, R"(add the enters counters (and move graft counters))");
    add(R"(Myriad)", K::Manual, R"(make the attacking token copies and exile them after combat)");
    add(R"(Intimidate)", K::Read);
    add(R"(Banding)", K::Partly, R"(form the band, assign and send the combat damage)");
    add(R"(Doctor's companion)", K::Ignored);
    add(R"(Dash)", K::Manual, R"(pay the alternative cost, give haste, return/sacrifice at end step (Blitz: draw))");
    add(R"(Undying)", K::Manual, R"(return it on death with the counter, if it had none)");
    add(R"(Replicate)", K::Manual, R"(pay the extra cost and copy the spell)");
    add(R"(Renown)", K::Read);
    add(R"(Evolve)", K::Manual, R"(add the counter when a bigger creature enters)");
    add(R"(Split second)", K::Manual, R"(not respond while it is on the stack; the server allows it)");
    add(R"(Prototype)", K::Manual, R"(pay the prototype cost and set the smaller size and colour)");
    add(R"(Offspring)", K::Manual, R"(pay the extra cost and make the 1/1 token copy)");
    add(R"(Mentor)", K::Manual, R"(add the +1/+1 counter on attack)");
    add(R"(Vanishing)", K::Manual, R"(add the counters on entering, remove one each upkeep, sacrifice)");
    add(R"(Strive)", K::Manual, R"(pay the extra cost per mode/target and resolve the extra part)");
    add(R"(Retrace)", K::Manual, R"(cast from the graveyard with the extra cost (and exile it, except Retrace))");
    add(R"(Living Weapon)", K::Read);
    add(R"(Job select)", K::Manual, R"(make the token and attach the Equipment)");
    add(R"(Specialize)", K::Manual, R"(pay, discard and change to the chosen face)");
    add(R"(Protection from blue)", K::Read);
    add(R"(Fuse)", K::Manual, R"(cast both halves together, pay both, resolve both)");
    add(R"(Extort)", K::Manual, R"(pay {W/B} on each spell and drain)");
    add(R"(Teamwork)", K::Manual, R"(tap the creatures and apply the bonus)");
    add(R"(Squad)", K::Manual, R"(pay the extra cost and make the token copies)");
    add(R"(Fading)", K::Manual, R"(add the counters on entering, remove one each upkeep, sacrifice)");
    add(R"(Double team)", K::Manual, R"(conjure the duplicate on attack and remove the keyword)");
    add(R"(Assist)", K::Manual, R"(let another player pay part of the cost)");
    add(R"(Umbra armor)", K::Manual, R"(destroy the Aura instead of the creature)");
    add(R"(Sunburst)", K::Manual, R"(add the enters counters (and move graft counters))");
    add(R"(Rampage)", K::Manual, R"(add +N/+N when it blocks / is blocked)");
    add(R"(Hideaway)", K::Manual, R"(look, exile one face down, put the rest on the bottom)");
    add(R"(Embalm)", K::Manual, R"(pay, exile it from the graveyard and make the token copy)");
    add(R"(Cipher)", K::Manual, R"(encode it on a creature, copy and cast it on combat damage)");
    add(R"(Casualty)", K::Manual, R"(pay the extra cost and copy the spell)");
    add(R"(Unleash)", K::Manual, R"(choose and add the counter or haste; apply unleash's can't block)");
    add(R"(Transmute)", K::Manual, R"(pay, discard/sacrifice, search for the same mana value)");
    add(R"(Skulk)", K::Read);
    add(R"(Scavenge)", K::Manual, R"(pay, exile it, add the counters)");
    add(R"(Hidden agenda)", K::Manual, R"(name the card(s) secretly before the game and reveal later)");
    add(R"(Emerge)", K::Partly, R"(work out the reduction, exile / tap / sacrifice, and pay by hand)");
    add(R"(Phasing)", K::Read);
    add(R"(More Than Meets the Eye)", K::Manual, R"(pay the alternative cost and put it in converted)");
    add(R"(Graft)", K::Manual, R"(add the enters counters (and move graft counters))");
    add(R"(For Mirrodin)", K::Manual, R"(make the token and attach the Equipment)");
    add(R"(CARDNAME must be blocked if able.)", K::Manual, R"(enforce it; granted copies of the same rule are reported)");
    add(R"(Blitz)", K::Manual, R"(pay the alternative cost, give haste, return/sacrifice at end step (Blitz: draw))");
    add(R"(Battle cry)", K::Manual, R"(apply the attack/block trigger)");
    add(R"(Annihilator)", K::Manual, R"(apply the attack/block trigger)");
    add(R"(Melee)", K::Manual, R"(apply the attack/block trigger)");
    add(R"(Eternalize)", K::Manual, R"(pay, exile it from the graveyard and make the token copy)");
    add(R"(Tribute)", K::Manual, R"(opponent chooses counters, or run the unpaid effect)");
    add(R"(Training)", K::Manual, R"(add the +1/+1 counter on attack)");
    add(R"(Spectacle)", K::Manual, R"(check the condition and pay the alternative cost)");
    add(R"(Riot)", K::Manual, R"(choose and add the counter or haste; apply unleash's can't block)");
    add(R"(Reinforce)", K::Manual, R"(pay, discard, add the counters)");
    add(R"(Protection from green)", K::Read);
    add(R"(MayFlashCost)", K::Manual, R"(work around the refusal; pay the extra mana or sacrifice at clean-up)");
    add(R"(Living metal)", K::Manual, R"(make it a creature on its controller's turn)");
    add(R"(Jump-start)", K::Manual, R"(cast from the graveyard with the extra cost (and exile it, except Retrace))");
    add(R"(Freerunning)", K::Manual, R"(check the condition and pay the alternative cost)");
    add(R"(Enlist)", K::Manual, R"(tap the helper and add its power)");
    add(R"(Conspire)", K::Manual, R"(pay the extra cost and copy the spell)");
    add(R"(Champion)", K::Manual, R"(exile another creature or sacrifice it; return it later)");
    add(R"(All creatures able to block CARDNAME do so.)", K::Manual, R"(enforce it; granted copies of the same rule are reported)");
    add(R"(Surge)", K::Manual, R"(check the condition and pay the alternative cost)");
    add(R"(Read ahead)", K::Read);
    add(R"(Ravenous)", K::Manual, R"(add X counters, draw if X is 5 or more)");
    add(R"(MayFlashSac)", K::Manual, R"(work around the refusal; pay the extra mana or sacrifice at clean-up)");
    add(R"(Haunt)", K::Manual, R"(both the enters and the haunted-creature-dies effect)");
    add(R"(Companion)", K::Partly, R"(pay {3} and move it to hand)");
    add(R"(Beam me up)", K::Manual, R"(cast from the graveyard with the extra cost (and exile it, except Retrace))");
    add(R"(Afterlife)", K::Manual, R"(make the Spirit tokens on death)");
    add(R"(Afflict)", K::Manual, R"(apply the attack/block trigger)");
    add(R"(Ingest)", K::Manual, R"(exile the top card on combat damage)");
    add(R"(Increment)", K::Manual, R"(add the counter when enough mana was spent)");
    add(R"(Escalate)", K::Manual, R"(pay the extra cost per mode/target and resolve the extra part)");
    add(R"(Dethrone)", K::Manual, R"(add the +1/+1 counter on attack)");
    add(R"(Amplify)", K::Manual, R"(add the enters counters (and move graft counters))");
    add(R"(A deck can have any number of cards named CARDNAME.)", K::Ignored);
    add(R"(Web-slinging)", K::Manual, R"(check the condition and pay the alternative cost)");
    add(R"(Provoke)", K::Manual, R"(untap the target and make it block)");
    add(R"(Storied)", K::Partly, R"(remember the story once the board falls below three)");
    add(R"(Recover)", K::Manual, R"(pay or exile it when a creature dies)");
    add(R"(Compleated)", K::Manual, R"(enter with two fewer loyalty if life was paid)");
    add(R"(Offering)", K::Manual, R"(sacrifice the creature and work out the reduced cost)");
    add(R"(Demonstrate)", K::Manual, R"(make the copies / free casts)");
    add(R"(CARDNAME can't attack or block alone.)", K::Manual, R"(enforce the restriction)");
    add(R"(Ripple)", K::Manual, R"(make the copies / free casts)");
    add(R"(Prevent all damage that would be dealt to CARDNAME.)", K::Manual, R"(undo the damage the server deals)");
    add(R"(Paradigm)", K::Manual, R"(exile it / keep it and recast the copy each turn)");
    add(R"(Impending)", K::Manual, R"(pay the cost, add the time counters, remove one each end step; not a creature until then)");
    add(R"(Epic)", K::Manual, R"(exile it / keep it and recast the copy each turn)");
    add(R"(CARDNAME can't attack alone.)", K::Manual, R"(enforce the restriction)");
    add(R"(CARDNAME can be your commander.)", K::Ignored);
    add(R"(DeckLimit)", K::Ignored);
    add(R"(Prevent all combat damage that would be dealt to CARDNAME.)", K::Manual, R"(undo the damage the server deals)");
    add(R"(Gravestorm)", K::Manual, R"(make the copies / free casts)");
    add(R"(MustBeBlockedByAll)", K::Manual, R"(enforce the blocks)");
    add(R"(CARDNAME can't attack or block.)", K::Manual, R"(enforce the restriction)");
    add(R"(Your minimum deck size is reduced by five.)", K::Ignored);
    add(R"(Transfigure)", K::Manual, R"(pay, discard/sacrifice, search for the same mana value)");
    add(R"(Protection from everything)", K::Read);
    add(R"(Protection from each color)", K::Read);
    add(R"(Prevent all combat damage that would be dealt to and dealt by CARDNAME.)", K::Manual, R"(undo the damage the server deals)");
    add(R"(MayEffectFromOpeningDeck)", K::Manual, R"(reveal or put it into play before turn one and apply the effect)");
    add(R"(Fortify)", K::Manual, R"(pay and attach / exchange)");
    add(R"(Double agenda)", K::Manual, R"(name the card(s) secretly before the game and reveal later)");
    add(R"(Decayed)", K::Manual, R"(can't block; sacrifice at end of combat)");
    add(R"(CARDNAME must be blocked by two or more creatures if able.)", K::Manual, R"(enforce the restriction)");
    add(R"(CARDNAME must be blocked by exactly one creature if able.)", K::Manual, R"(enforce the restriction)");
    add(R"(CARDNAME can't block unless at least two other creatures block.)", K::Manual, R"(enforce the restriction)");
    add(R"(CARDNAME can't block unless a creature with greater power also blocks.)", K::Manual, R"(enforce the restriction)");
    add(R"(CARDNAME can't block alone.)", K::Manual, R"(enforce the restriction)");
    add(R"(CARDNAME can't attack unless at least two other creatures attack.)", K::Manual, R"(enforce the restriction)");
    add(R"(CARDNAME can't attack unless a creature with greater power also attacks.)", K::Manual, R"(enforce the restriction)");
    add(R"(CARDNAME can't attack unless a black or green creature also attacks.)", K::Manual, R"(enforce the restriction)");
    add(R"(Bands with other)", K::Manual, R"(form the band and assign the combat damage by hand)");
    add(R"(Aura swap)", K::Manual, R"(pay and attach / exchange)");
    add(R"(Your starting hand size is five.)", K::Ignored);
    add(R"(Your deck can't have basic land cards.)", K::Ignored);
    add(R"(Remove CARDNAME from your deck before playing if you're not playing for ante.)", K::Ignored);
    add(R"(CARDNAME can only attack alone.)", K::Manual, R"(enforce the restriction)");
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
    add(R"(Bargain)", K::Partly, R"(sacrifice the artifact, enchantment or token while casting)");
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
    // Each row is verified by its issue. Card rows are keyed by name; tests/rules/known_problems_test.cpp checks the
    // names against the card data where it is present, so a rename fails there.
    static const QList<KnownProblem> problems = [] {
        QList<KnownProblem> t;
        const auto card = [&](const char *name, int issue, const char *action) {
            t.append({QString::fromUtf8(name), QString(), issue, QString::fromUtf8(action)});
        };
        const auto keyword = [&](const char *family, int issue, const char *action) {
            t.append({QString(), QString::fromUtf8(family), issue, QString::fromUtf8(action)});
        };
        const char *payByHand = "pay this cost by hand";
        card("Sasaya, Orochi Ascendant", 2919, payByHand);
        card("Illuminated Folio", 2919, payByHand);
        const char *martyr = "reveal the cards and sacrifice it by hand";
        card("Martyr of Sands", 2919, martyr);
        card("Martyr of Frost", 2919, martyr);
        card("Martyr of Bones", 2919, martyr);
        card("Martyr of Ashes", 2919, martyr);
        card("Martyr of Spores", 2919, martyr);
        card("Vesuvan Shapeshifter", 2917, "after an undo of turning it face down, check by hand what it copies");
        card("Pattern Matcher", 2918, "check by hand that its search leaves out this card");
        const char *damaged = "work out by hand how much damage a blocker that already has damage still needs";
        keyword("Infect", 2915, damaged);
        keyword("Wither", 2915, damaged);
        return t;
    }();
    return problems;
}

QString knownProblemSentence(const KnownProblem &problem)
{
    return QStringLiteral("Known problem, see issue #%1: %2.").arg(problem.issue).arg(problem.action);
}

QList<KeywordGap> knownProblemGaps(const CardFace &face, const FaceSupport &support, const QList<KnownProblem> &problems)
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
