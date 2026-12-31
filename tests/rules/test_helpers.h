/** @file test_helpers.h
 *  @brief The script-reading helpers the rules tests share.
 *  @ingroup Tests
 *
 *  A test takes the ones it uses with `using rules_test::supported;` (and so on) inside its own unnamed namespace.
 *  The reasonsOf() helpers differ in what they read, so each has its own namespace. A test that needs something else
 *  keeps its own function. scripts/rules_helpers_codemod.py moves the tests whose copy is the same as one here
 *  (#4655).
 */

#pragma once

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

namespace rules_test
{

/// The first face of @p text; an empty face when it has none.
inline rules::CardFace parseFace(const char *text)
{
    return rules::CardScript::parse(QString::fromUtf8(text)).faces.value(0);
}

inline rules::CardFace parseFace(const QString &text)
{
    return rules::CardScript::parse(text).faces.value(0);
}

/// The support of a sorcery whose one spell ability is `A:SP$ <ability>`, with @p extra lines (SVars) after it.
inline rules::FaceSupport sorcerySupport(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return rules::checkSupport(rules::CardScript::parse(text).faces[0]);
}

/// Whether that sorcery has one ability and it is supported.
inline bool supported(const char *ability, const char *extra = "")
{
    const rules::FaceSupport support = sorcerySupport(ability, extra);
    return support.abilities.size() == 1 && support.abilities[0].supported;
}

/// The first ability of that sorcery; a default one when it has none.
inline rules::AbilitySupport abilitySupport(const char *ability, const char *extra = "")
{
    const rules::FaceSupport support = sorcerySupport(ability, extra);
    return support.abilities.isEmpty() ? rules::AbilitySupport() : support.abilities[0];
}

/// The same questions about the first ability only, whatever else the script has.
namespace first_ability
{
inline bool supported(const char *ability, const char *extra = "")
{
    return abilitySupport(ability, extra).supported;
}

/// Why the first ability is refused, comma separated.
inline QString reasonsOf(const rules::FaceSupport &support)
{
    if (support.abilities.isEmpty()) {
        return QStringLiteral("<no ability>");
    }
    return support.abilities[0].reasons.join(QLatin1Char(','));
}
} // namespace first_ability

/// reasonsOf() for one ability line, checked as a link.
namespace ability_link
{
inline QStringList reasonsOf(const char *line, const QMap<QString, QString> *svars = nullptr)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(line)), false, svars);
}
} // namespace ability_link

/// reasonsOf() for a whole script: the reasons of every ability of its first face.
namespace whole_script
{
inline QStringList reasonsOf(const char *script)
{
    const rules::FaceSupport support =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(script)).faces[0]);
    QStringList all;
    for (const rules::AbilitySupport &ability : support.abilities) {
        all.append(ability.reasons);
    }
    return all;
}
} // namespace whole_script

} // namespace rules_test
