// CHANGEZONE-MANDATORY: `Mandatory$ True` on a targeted ChangeZone only says the caster can't decline.
// Ability lines below are copied from Forge scripts as test input; the cards are not copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

static QStringList reasons(const char *text)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(text)));
}

TEST(ChangeZoneMandatory, TargetedBattlefieldMoveAcceptsMandatory)
{
    const QStringList r = reasons("DB$ ChangeZone | ValidTgts$ Permanent.Other+YouCtrl | Mandatory$ True | "
                                  "TgtPrompt$ Select another target permanent you control | Origin$ Battlefield | "
                                  "Destination$ Exile | RememberChanged$ True");
    EXPECT_FALSE(r.contains(QStringLiteral("param:ChangeZone.Mandatory"))) << r.join(',').toStdString();
}

TEST(ChangeZoneMandatory, TargetedGraveyardMoveAcceptsMandatory)
{
    const QStringList r = reasons("SP$ ChangeZone | ValidTgts$ Creature.YouOwn | Mandatory$ True | "
                                  "Origin$ Graveyard | Destination$ Hand");
    EXPECT_FALSE(r.contains(QStringLiteral("param:ChangeZone.Mandatory"))) << r.join(',').toStdString();
}
