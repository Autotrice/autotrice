// T8-127: card-valued references, ChoiceZone.
// `ChoiceZone$` names the zone a pick is made from. It is read where the effect already reads that zone: a
// ChangeZone whose ChoiceZone$ is exactly its Origin$ moves from that same zone either way, and a plain
// Manifest with `Choices$ Card.YouCtrl | ChoiceZone$ Hand` manifests cards of the caster's own hand. A zone the
// effect does not read, a ChoiceZone$ that narrows a multi-zone origin, another chooser or another pool stays
// manual.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

FaceSupport checkFace(const QString &body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + body + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

QStringList reasonsOf(const FaceSupport &support)
{
    return support.abilities.isEmpty() ? QStringList() : support.abilities[0].reasons;
}

bool hasReason(const FaceSupport &support, const QString &reason)
{
    return reasonsOf(support).contains(reason);
}

std::string joined(const FaceSupport &support)
{
    return reasonsOf(support).join(QLatin1Char(',')).toStdString();
}

} // namespace

// ---- ChangeZone: ChoiceZone$ equal to Origin$ ----

// Broodcaller Scourge / Emergency Powers: the move already picks from Origin$, so naming the same zone changes
// nothing.
TEST(T8_127CardValuedReferencesChoiceZone, ChangeZoneReadsChoiceZoneEqualToOrigin)
{
    for (const char *origin : {"Hand", "Graveyard", "Exile"}) {
        const QString zone = QLatin1String(origin);
        const FaceSupport s = checkFace(QStringLiteral("A:SP$ ChangeZone | Origin$ ") + zone +
                                        QStringLiteral(" | Destination$ Battlefield | ChoiceZone$ ") + zone);
        EXPECT_FALSE(hasReason(s, QStringLiteral("param:ChangeZone.ChoiceZone"))) << origin << ": " << joined(s);
    }
}

// A case-different spelling names the same zone.
TEST(T8_127CardValuedReferencesChoiceZone, ChangeZoneChoiceZoneComparisonIsCaseInsensitive)
{
    const FaceSupport s =
        checkFace(QStringLiteral("A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChoiceZone$ hand"));
    EXPECT_FALSE(hasReason(s, QStringLiteral("param:ChangeZone.ChoiceZone"))) << joined(s);
}

// A ChoiceZone$ that is not the origin could narrow the pool: the server ignores it, so it stays manual.
TEST(T8_127CardValuedReferencesChoiceZone, ChangeZoneKeepsChoiceZoneOtherThanOriginManual)
{
    const FaceSupport s =
        checkFace(QStringLiteral("A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChoiceZone$ Graveyard"));
    EXPECT_TRUE(hasReason(s, QStringLiteral("param:ChangeZone.ChoiceZone"))) << joined(s);
}

// A multi-zone origin is not equal to one named zone: the pick could be restricted to one of them.
TEST(T8_127CardValuedReferencesChoiceZone, ChangeZoneKeepsAChoiceZoneNarrowingAMultiZoneOriginManual)
{
    const FaceSupport s =
        checkFace(QStringLiteral("A:SP$ ChangeZone | Origin$ Hand,Graveyard | Destination$ Exile | ChoiceZone$ Hand"));
    EXPECT_TRUE(hasReason(s, QStringLiteral("param:ChangeZone.ChoiceZone"))) << joined(s);
}

// No Origin$: the default pool is not written down, so ChoiceZone$ is not compared against it.
TEST(T8_127CardValuedReferencesChoiceZone, ChangeZoneKeepsChoiceZoneWithoutOriginManual)
{
    const FaceSupport s =
        checkFace(QStringLiteral("A:SP$ ChangeZone | Destination$ Battlefield | ChoiceZone$ Battlefield"));
    EXPECT_TRUE(hasReason(s, QStringLiteral("param:ChangeZone.ChoiceZone"))) << joined(s);
}

// Candela: the granted ChangeZone reads the same zone, so the grant does not report it either.
TEST(T8_127CardValuedReferencesChoiceZone, GrantedChangeZoneReadsChoiceZoneEqualToOrigin)
{
    const QString text =
        QStringLiteral("Name:Test Lord\nManaCost:2\nTypes:Artifact\n"
                       "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ C\n"
                       "SVar:C:AB$ ChangeZone | Cost$ 1 | Origin$ Hand | Destination$ Battlefield | ChoiceZone$ %1\n");
    const CardFace same = CardScript::parse(QStringLiteral("") + text.arg(QStringLiteral("Hand"))).faces[0];
    const QStringList sameReasons = checkStaticLine(same, same.statics.value(0));
    EXPECT_FALSE(sameReasons.contains(QStringLiteral("granted:param:ChangeZone.ChoiceZone")))
        << sameReasons.join(QLatin1Char(',')).toStdString();
    const CardFace other = CardScript::parse(text.arg(QStringLiteral("Graveyard"))).faces[0];
    const QStringList otherReasons = checkStaticLine(other, other.statics.value(0));
    EXPECT_TRUE(otherReasons.contains(QStringLiteral("granted:param:ChangeZone.ChoiceZone")))
        << otherReasons.join(QLatin1Char(',')).toStdString();
}

// ---- Manifest: Choices$ from the caster's own hand ----

// Scroll of Fate: "you may manifest a card from your hand".
TEST(T8_127CardValuedReferencesChoiceZone, ManifestReadsAHandChoices)
{
    const FaceSupport s =
        checkFace(QStringLiteral("A:AB$ Manifest | Cost$ T | Choices$ Card.YouCtrl | ChoiceZone$ Hand"));
    EXPECT_TRUE(reasonsOf(s).isEmpty()) << joined(s);
}

// Card.YouOwn is the same pool: every card of the caster's hand is theirs.
TEST(T8_127CardValuedReferencesChoiceZone, ManifestReadsAHandChoicesOfOwnCards)
{
    const FaceSupport s =
        checkFace(QStringLiteral("A:AB$ Manifest | Cost$ T | Choices$ Card.YouOwn | ChoiceZone$ Hand"));
    EXPECT_TRUE(reasonsOf(s).isEmpty()) << joined(s);
}

// Another zone is not the caster's hand: the handler reads only the hand.
TEST(T8_127CardValuedReferencesChoiceZone, ManifestKeepsANonHandChoiceZoneManual)
{
    const FaceSupport s = checkFace(QStringLiteral("A:AB$ Manifest | Choices$ Card.YouCtrl | ChoiceZone$ Graveyard"));
    EXPECT_TRUE(hasReason(s, QStringLiteral("param:Manifest.ChoiceZone"))) << joined(s);
}

// Kozilek, the Broken Reality: each targeted player picks from their own hand; only the caster's hand is read.
TEST(T8_127CardValuedReferencesChoiceZone, ManifestKeepsAHandChoicesWithADefinedPlayerManual)
{
    const FaceSupport s = checkFace(QStringLiteral("A:SP$ Manifest | Choices$ Card.YouCtrl | ChoiceZone$ Hand | "
                                                   "DefinedPlayer$ Targeted"));
    EXPECT_FALSE(reasonsOf(s).isEmpty()) << joined(s);
}

// A pool that is not the caster's own cards is not offered.
TEST(T8_127CardValuedReferencesChoiceZone, ManifestKeepsAnOpponentHandChoicesManual)
{
    const FaceSupport s = checkFace(QStringLiteral("A:AB$ Manifest | Choices$ Card.OppCtrl | ChoiceZone$ Hand"));
    EXPECT_TRUE(hasReason(s, QStringLiteral("param:Manifest.Choices"))) << joined(s);
}

// The selector's own unsupported terms are reported as `valid:<term>`.
TEST(T8_127CardValuedReferencesChoiceZone, ManifestKeepsAnUnknownSelectorTermManual)
{
    const FaceSupport s =
        checkFace(QStringLiteral("A:AB$ Manifest | Choices$ Card.YouCtrl+NotARealTerm | ChoiceZone$ Hand"));
    EXPECT_FALSE(reasonsOf(s).isEmpty()) << joined(s);
    EXPECT_TRUE(reasonsOf(s).join(QLatin1Char(',')).contains(QStringLiteral("valid:"))) << joined(s);
}

// A ChoiceZone$ without Choices$ names nothing to pick.
TEST(T8_127CardValuedReferencesChoiceZone, ManifestKeepsAChoiceZoneWithoutChoicesManual)
{
    const FaceSupport s = checkFace(QStringLiteral("A:AB$ Manifest | ChoiceZone$ Hand"));
    EXPECT_TRUE(hasReason(s, QStringLiteral("param:Manifest.ChoiceZone"))) << joined(s);
}

// RememberManifested on the hand pick is a producer: the chain accepts a later `Defined$ Remembered` link
// (the server marks the remembering as produced).
TEST(T8_127CardValuedReferencesChoiceZone, ManifestHandChoicesCanRememberItsPicks)
{
    const FaceSupport s = checkFace(QStringLiteral("A:SP$ Manifest | Choices$ Card.YouCtrl | ChoiceZone$ Hand | "
                                                   "RememberManifested$ True | SubAbility$ DBPut\n"
                                                   "SVar:DBPut:DB$ PutCounter | Defined$ Remembered | "
                                                   "CounterType$ P1P1 | CounterNum$ 1"));
    EXPECT_TRUE(reasonsOf(s).isEmpty()) << joined(s);
}
