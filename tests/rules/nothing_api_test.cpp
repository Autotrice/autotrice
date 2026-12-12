#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(NothingApi, NoOpLinkIsSupported)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ Charm | Choices$ DBA,DBB | CharmNum$ 1"));
    face.svars.insert("DBA", "DB$ Nothing | SpellDescription$ Do nothing.");
    face.svars.insert("DBB", "DB$ Draw | NumCards$ 1 | Defined$ You");
    const FaceSupport s = checkSupport(face);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}
