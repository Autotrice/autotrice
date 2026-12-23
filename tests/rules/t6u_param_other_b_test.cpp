// t6u-param-other-b: parameters that were the only blocker of a card, one API at a time:
// Protection's `Gains$ <card type|colorless>`, Poison's generic `ConditionCheckSVar$` gate,
// Manifest's `Shuffle$ True` on a remembered pile, RemoveFromCombat's
// `UnblockCreaturesBlockedOnlyBy$` naming the removed creature, and TargetOnly's `Origin$`
// when it agrees with the zone the target is picked in. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QString reasonsOf(const CardFace &face)
{
    QStringList all;
    for (const AbilitySupport &ability : checkSupport(face).abilities) {
        all.append(ability.reasons);
    }
    return all.join(QLatin1String("; "));
}

bool faceSupported(const CardFace &face)
{
    const FaceSupport support = checkSupport(face);
    return !support.vetoed && !support.abilities.isEmpty() && support.abilities[0].supported;
}

/// One spell ability on a made-up sorcery.
CardFace spellFace(const QString &line)
{
    const CardScript script = CardScript::parse(QStringLiteral("Name:T\nManaCost:G\nTypes:Sorcery\nA:%1\n").arg(line));
    return script.faces.size() == 1 ? script.faces[0] : CardFace();
}

bool spellSupported(const QString &line)
{
    return faceSupported(spellFace(line));
}

/// One triggered ability (with its Execute$ chain in a face SVar) on a made-up creature.
bool triggeredSupported(const char *mode, const char *effect)
{
    const CardScript script = CardScript::parse(
        QStringLiteral("Name:T\nManaCost:G\nTypes:Creature Wolf\nPT:2/2\nT:Mode$ ") + QString::fromLatin1(mode) +
        QStringLiteral(" | ValidCard$ Card.Self | Execute$ Eff\nSVar:Eff:") + QString::fromLatin1(effect) +
        QLatin1Char('\n'));
    return script.faces.size() == 1 && faceSupported(script.faces[0]);
}
} // namespace

// --- Protection: Gains$ reads card types and colorless, like Choices$ does. ---
TEST(T6uParamOtherB, ProtectionGainsReadsCardTypesAndColorless)
{
    for (const char *gains : {"Artifact", "Creature", "colorless", "red,Artifact"}) {
        EXPECT_TRUE(spellSupported(
            QStringLiteral("SP$ Protection | ValidTgts$ Creature | Gains$ %1").arg(QString::fromLatin1(gains))))
            << gains;
    }
    // A quality the keyword reader can't name, and a chosen color (the choice lives on the
    // source, which an until-end-of-turn buff can't read), stay manual.
    for (const char *gains : {"bogus", "ChosenColor"}) {
        EXPECT_FALSE(spellSupported(
            QStringLiteral("SP$ Protection | ValidTgts$ Creature | Gains$ %1").arg(QString::fromLatin1(gains))))
            << gains;
    }
}

// --- Protection: a permanent's activated ability does have a chosen colour to read. ---
TEST(T6uParamOtherB, ProtectionGainsChosenColorOnAPermanent)
{
    CardFace face;
    face.abilities.append(
        ScriptAbility::parse("AB$ Protection | Cost$ Sac<1/CARDNAME> | ValidTgts$ Creature | Gains$ ChosenColor"));
    EXPECT_TRUE(faceSupported(face)) << reasonsOf(face).toStdString();
}

// --- Protection: a ChooseColor earlier in the chain hands its colour to the links after it. ---
TEST(T6uParamOtherB, ProtectionGainsChosenColorAfterAnEarlierChoice)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse("AB$ ChooseColor | Cost$ 0 | Defined$ You | SubAbility$ DBProtect"));
    face.svars.insert("DBProtect", "DB$ Protection | ValidTgts$ Creature | Gains$ ChosenColor");
    EXPECT_TRUE(faceSupported(face)) << reasonsOf(face).toStdString();

    // Without a choice earlier in the chain the same sub-ability has no colour to read.
    CardFace noChoice;
    noChoice.abilities.append(ScriptAbility::parse("AB$ Draw | NumCards$ 1 | SubAbility$ DBProtect"));
    noChoice.svars.insert("DBProtect", "DB$ Protection | ValidTgts$ Creature | Gains$ ChosenColor");
    EXPECT_FALSE(faceSupported(noChoice)) << reasonsOf(noChoice).toStdString();
}

// --- Poison: ConditionCheckSVar$ is the resolver's generic gate, so it is judged, not refused. ---
TEST(T6uParamOtherB, PoisonReadsTheGenericConditionGate)
{
    CardFace readable;
    readable.abilities.append(ScriptAbility::parse("AB$ Poison | Cost$ 0 | ValidTgts$ Player | ConditionCheckSVar$ X | "
                                                   "ConditionSVarCompare$ LT9 | Num$ 1"));
    readable.svars.insert("X", "TargetedPlayer$Counters.Poison");
    EXPECT_TRUE(faceSupported(readable));

    // An SVar the count reader can't work out stays a reason.
    CardFace unreadable = readable;
    unreadable.svars.insert("X", "Bogus$Whatever");
    EXPECT_FALSE(faceSupported(unreadable));

    // A compare without the check it compares is refused too.
    CardFace loneCompare;
    loneCompare.abilities.append(
        ScriptAbility::parse("AB$ Poison | Cost$ 0 | ValidTgts$ Player | ConditionSVarCompare$ LT9 | Num$ 1"));
    EXPECT_FALSE(faceSupported(loneCompare));
}

// --- Manifest: Shuffle$ on a face-down pile is a no-op; the library-top form stays manual. ---
TEST(T6uParamOtherB, ManifestPileShuffleIsANoOp)
{
    CardFace pile;
    pile.abilities.append(
        ScriptAbility::parse("SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | "
                             "ChangeType$ Creature | RememberChanged$ True | SubAbility$ DBManifest"));
    pile.svars.insert("DBManifest", "DB$ Manifest | Defined$ Remembered | Shuffle$ True");
    EXPECT_TRUE(faceSupported(pile)) << reasonsOf(pile).toStdString();

    // Shuffling the library after taking its top card would break the manifest's undo.
    EXPECT_FALSE(spellSupported("SP$ Manifest | Shuffle$ True"));
    // A value other than True/False is not read.
    EXPECT_FALSE(spellSupported("SP$ Manifest | Shuffle$ Maybe"));
}

// --- RemoveFromCombat: UnblockCreaturesBlockedOnlyBy$ may name the removed creature's
//     other spelling (TriggeredBlocker vs TriggeredBlockerLKICopy). ---
TEST(T6uParamOtherB, RemoveFromCombatUnblockNamesTheRemovedCreature)
{
    EXPECT_TRUE(triggeredSupported("AttackerBlockedByCreature",
                                   "DB$ RemoveFromCombat | Defined$ TriggeredBlockerLKICopy | "
                                   "UnblockCreaturesBlockedOnlyBy$ TriggeredBlocker"));
    EXPECT_TRUE(triggeredSupported("AttackerBlockedByCreature",
                                   "DB$ RemoveFromCombat | Defined$ TriggeredBlocker | "
                                   "UnblockCreaturesBlockedOnlyBy$ TriggeredBlockerLKICopy"));
    // A different creature is not the one removed, so the unblock rule is not the one the
    // handler can apply.
    EXPECT_FALSE(triggeredSupported("AttackerBlockedByCreature",
                                    "DB$ RemoveFromCombat | Defined$ TriggeredBlockerLKICopy | "
                                    "UnblockCreaturesBlockedOnlyBy$ TriggeredAttackerLKICopy"));
}

// --- TargetOnly: Origin$ is read when it is the zone the target is already picked in. ---
TEST(T6uParamOtherB, TargetOnlyOriginAgreesWithTargetZone)
{
    // The default pick zone is the battlefield.
    const CardFace plain = spellFace("SP$ TargetOnly | ValidTgts$ Creature | Origin$ Battlefield");
    EXPECT_TRUE(faceSupported(plain)) << reasonsOf(plain).toStdString();
    // Origin$ naming the same zone as TgtZone$ adds nothing.
    const CardFace grave = spellFace("SP$ TargetOnly | ValidTgts$ Creature | Origin$ Graveyard | TgtZone$ Graveyard | "
                                     "TargetMin$ 0 | TargetMax$ 2");
    EXPECT_TRUE(faceSupported(grave)) << reasonsOf(grave).toStdString();
    // A card in another zone than the one picked would be the wrong card.
    EXPECT_FALSE(spellSupported("SP$ TargetOnly | ValidTgts$ Creature | Origin$ Graveyard"));
    EXPECT_FALSE(spellSupported("SP$ TargetOnly | ValidTgts$ Creature | Origin$ Hand | TgtZone$ Graveyard"));
}
