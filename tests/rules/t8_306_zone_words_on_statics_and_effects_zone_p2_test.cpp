// t8-306 (part 2): zone words on statics. A static that grants Jump-start to cards in a graveyard (and, for the spell
// cast from there, the stack) is read by the zone keyword reader. Made-up scripts.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList faceReasons(const QString &script)
{
    const FaceSupport support = checkSupport(CardScript::parse(script).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

QString staticFace(const char *line)
{
    return QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Dragon\nPT:1/1\n") + QString::fromLatin1(line) +
           QLatin1Char('\n');
}

std::string joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", ")).toStdString();
}

} // namespace

TEST(T8_306ZoneWordsP2, JumpStartGrantInGraveyardAndStackIsRead)
{
    // Niv-Mizzet, Supreme: two-colour instants and sorceries in your graveyard have jump-start.
    const QStringList reasons = faceReasons(staticFace(
        "S:Mode$ Continuous | Affected$ Instant.YouCtrl+numColorsEQ2,Sorcery.YouCtrl+numColorsEQ2 | AffectedZone$ "
        "Graveyard,Stack | AddKeyword$ Jump-start | Description$ x"));
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}

TEST(T8_306ZoneWordsP2, JumpStartGrantInGraveyardAloneIsRead)
{
    const QStringList reasons = faceReasons(
        staticFace("S:Mode$ Continuous | Affected$ Instant.YouOwn | AffectedZone$ Graveyard | AddKeyword$ Jump-start | "
                   "Description$ x"));
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}

TEST(T8_306ZoneWordsP2, JumpStartGrantInHandStaysManual)
{
    // The hand reader runs no Jump-start: the zone word alone is not enough.
    const QStringList reasons = faceReasons(
        staticFace("S:Mode$ Continuous | Affected$ Instant.YouOwn | AffectedZone$ Hand | AddKeyword$ Jump-start | "
                   "Description$ x"));
    EXPECT_FALSE(reasons.isEmpty());
}

TEST(T8_306ZoneWordsP2, GraveyardAndExileStaysManual)
{
    const QStringList reasons = faceReasons(staticFace(
        "S:Mode$ Continuous | Affected$ Instant.YouOwn | AffectedZone$ Graveyard,Exile | AddKeyword$ Jump-start | "
        "Description$ x"));
    EXPECT_FALSE(reasons.isEmpty());
}
