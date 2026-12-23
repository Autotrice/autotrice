// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Zone-move options: ChangeType on a Dig pick and on a battlefield pick naming a trigger's player.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList reasons(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)));
}

bool hasPrefix(const QStringList &list, const char *prefix)
{
    for (const QString &each : list) {
        if (each.startsWith(QLatin1String(prefix))) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST(T8ZoneMoveOptionsChangetypeSpecTest, DigReadsChangeTypeAsItsPickFilter)
{
    // Chrome Courier: ChangeType$ Card is the older spelling of ChangeValid$ on a Dig.
    EXPECT_FALSE(reasons("DB$ Dig | DigNum$ 2 | ChangeNum$ 1 | Reveal$ True | ChangeType$ Card | DestinationZone2$ "
                         "Graveyard")
                     .contains(QStringLiteral("param:Dig.ChangeType")));
    EXPECT_FALSE(reasons("DB$ Dig | DigNum$ 2 | ChangeNum$ 1 | ChangeType$ Creature.Legendary")
                     .contains(QStringLiteral("param:Dig.ChangeType")));
    // The selector itself is still judged: an unreadable one is a valid: blocker.
    EXPECT_TRUE(hasPrefix(reasons("DB$ Dig | DigNum$ 2 | ChangeNum$ 1 | ChangeType$ Creature.notAProperty"), "valid:"));
    // One filter only: both keys must agree.
    EXPECT_TRUE(reasons("DB$ Dig | DigNum$ 2 | ChangeNum$ 1 | ChangeValid$ Creature | ChangeType$ Land")
                    .contains(QStringLiteral("param:Dig.ChangeType")));
    EXPECT_FALSE(reasons("DB$ Dig | DigNum$ 2 | ChangeNum$ 1 | ChangeValid$ Creature | ChangeType$ Creature")
                     .contains(QStringLiteral("param:Dig.ChangeType")));
}

TEST(T8ZoneMoveOptionsChangetypeSpecTest, BattlefieldPickReadsChangeTypeNamingATriggerPlayer)
{
    // Blizzard Specter: the damaged player chooses a permanent they control.
    EXPECT_FALSE(reasons("DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Hidden$ True | ChangeType$ "
                         "Permanent.ControlledBy TriggeredTarget | ChangeNum$ 1 | Chooser$ TriggeredTarget | "
                         "Mandatory$ True")
                     .contains(QStringLiteral("param:ChangeZone.ChangeType")));
    // Confounding Conundrum: the controller of the triggering permanent chooses.
    EXPECT_FALSE(reasons("DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Hidden$ True | ChangeType$ "
                         "Land.ControlledBy TriggeredCardController | ChangeNum$ 1 | Chooser$ "
                         "TriggeredCardController | Mandatory$ True")
                     .contains(QStringLiteral("param:ChangeZone.ChangeType")));
}
