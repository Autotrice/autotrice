// t8-216 (part 2): zone words on ChangeZoneAll. A mass move may name several origin zones without
// UseAllOriginZones; the server runs one move per origin, so the check accepts the shapes it can run.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList reasonsOf(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, nullptr);
}

bool hasOrigin(const QStringList &reasons)
{
    for (const QString &r : reasons) {
        if (r.startsWith(QLatin1String("zone:ChangeZoneAll.Origin."))) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST(T8_216ZoneWordsP2, GraveyardAndExileToHand)
{
    // Cantankerous Keepers / Grub's Command
    EXPECT_FALSE(hasOrigin(
        reasonsOf("DB$ ChangeZoneAll | ChangeType$ Elf.IsRemembered | Origin$ Graveyard,Exile | Destination$ Hand")));
}

TEST(T8_216ZoneWordsP2, GraveyardAndHandToExile)
{
    EXPECT_FALSE(hasOrigin(
        reasonsOf("DB$ ChangeZoneAll | ChangeType$ Card.OppCtrl | Origin$ Graveyard,Hand | Destination$ Exile")));
}

TEST(T8_216ZoneWordsP2, BattlefieldAndGraveyardToExile)
{
    // Moratorium Stone shape
    EXPECT_FALSE(hasOrigin(
        reasonsOf("DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Battlefield,Graveyard | Destination$ Exile")));
}

TEST(T8_216ZoneWordsP2, StaysManual)
{
    // The destination is one of the origins.
    EXPECT_TRUE(
        hasOrigin(reasonsOf("DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard,Exile | Destination$ Exile")));
    // The same origin twice.
    EXPECT_TRUE(
        hasOrigin(reasonsOf("DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard,Graveyard | Destination$ Hand")));
    // The command zone is not moved from.
    EXPECT_TRUE(
        hasOrigin(reasonsOf("DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard,Command | Destination$ Hand")));
    // A library destination needs the shuffle form.
    EXPECT_TRUE(
        hasOrigin(reasonsOf("DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard,Exile | Destination$ Library")));
}
