#ifndef COCKATRICE_EFFECTS_SECRET_NUMBER_EXPAND_H
#define COCKATRICE_EFFECTS_SECRET_NUMBER_EXPAND_H

// SECRET-NUMBERS: "each player secretly chooses a number, then those numbers are revealed" (`ChooseNumber |
// Defined$ Player | Secretly$ True` with a result sub-ability: Wheel of Misfortune, Menacing Ogre, Expert-Level Safe,
// Goblin Game). Expanded while the resolver plans the chain, like Vote (vote_expand.h): each player answers their own
// private prompt, so nobody sees another's number before all are in, and planning again replays the same answers. The
// link stays in the chain as a marker carrying `NumbersChosen`; ChooseNumberHandler reveals the numbers from it. The
// results are then spliced after it, in Forge's order: MatchedAbility$ / UnmatchedAbility$ (all numbers equal or not),
// ChooseNumberSubAbility$ once per chooser, then Highest$, Lowest$ and NotLowest$ once per qualifying player.

#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_prompt.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/link_specs/secret_number_link_spec.h>

namespace secretnumberexpand
{

/// One run of a per-player result: @p key is the sub-ability's SVar, @p number what @p player chose.
struct Pass
{
    Server_Player *player = nullptr;
    QString key;
    int number = 0;
};

/// Who chooses. With @p targetsGone every target of the spell is already gone or illegal, so it fizzles at resolve
/// (CR 608.2b).
struct Choosers
{
    QList<Server_Player *> players;
    bool targetsGone = false;
};

/// The link param of the marker: `<player id>:<number>` for each chooser, in the order they chose.
inline QString markerParam()
{
    return QStringLiteral("NumbersChosen");
}

/// @p link with each amount that reads the chosen number (literally, or through an SVar defined as it) turned into the
/// inline number @p number.
inline rules::ScriptAbility withChosenNumber(rules::ScriptAbility link, const QMap<QString, QString> &svars, int number)
{
    const QString count = QStringLiteral("Count$ChosenNumber");
    for (auto &param : link.params) {
        const QString value = param.second.trimmed();
        const QString read = svars.value(value, value).trimmed();
        if (read == count || read.startsWith(count + QLatin1Char('/'))) {
            param.second = QStringLiteral("Number$%1").arg(number) + read.mid(count.size());
        }
    }
    return link;
}

/// Expands @p link when it is a secret group ChooseNumber: asks each chooser of @p who, appends the marker to
/// @p chain, then hands Matched / Unmatched to @p spliceLink, the per-player results to @p splicePasses and, with
/// RememberHighest$, the highest choosers to @p remember. Returns false (doing nothing) for any other link. When
/// the targets are gone nobody is asked: only the link is appended and nothing is remembered or spliced.
template <typename Ask, typename Splice, typename SplicePasses, typename Remember>
bool expand(const rules::ScriptAbility &link,
            const rules::CardFace &face,
            const Choosers &who,
            QList<rules::ScriptAbility> &chain,
            Ask &&ask,
            Splice &&spliceLink,
            SplicePasses &&splicePasses,
            Remember &&remember,
            bool &halted,
            QString &refusal)
{
    const rules::SecretNumberLinkSpec linkSpec{link};
    if (link.api != QLatin1String("ChooseNumber")) {
        return false;
    }
    const rules::ChooseNumberSpec spec = rules::ChooseNumberSpec::parse(link, &face.svars);
    if (!spec.group) {
        return false;
    }
    const QList<Server_Player *> &choosers = who.players;
    if (who.targetsGone) {
        chain.append(link);
        return true;
    }
    const auto refuse = [&](const QString &why) {
        halted = true;
        refusal = why;
        gaplog::noteResolveGap(choosers.isEmpty() ? nullptr : choosers.first()->getGame(),
                               QStringLiteral("refused:resolve"), face.name, {}, link.api, why,
                               QStringLiteral("resolve"));
        return true;
    };
    if (choosers.isEmpty() || !spec.reasons.isEmpty()) {
        return refuse(QStringLiteral("nobody can choose a number here; resolve it by hand"));
    }
    const QString title = linkSpec.listTitle().trimmed();
    QList<int> numbers;
    for (Server_Player *chooser : choosers) {
        PromptSpec prompt;
        prompt.responderId = chooser->getPlayerId();
        prompt.text = !title.isEmpty() ? title : QStringLiteral("Secretly choose a number for %1").arg(face.name);
        prompt.min = spec.min;
        prompt.max = spec.max;
        if (spec.unbounded) {
            prompt.kind = PromptSpec::PickAmounts;
            PromptOption option;
            option.key = QStringLiteral("number");
            option.label = QStringLiteral("Number");
            option.max = spec.max;
            prompt.options.append(option);
        } else {
            prompt.kind = PromptSpec::PickMode;
            prompt.min = 1;
            prompt.max = 1;
            for (int n = spec.min; n <= spec.max; ++n) {
                PromptOption option;
                option.key = QString::number(n);
                option.label = option.key;
                prompt.options.append(option);
            }
        }
        QStringList keys;
        if (!ask(prompt, keys)) {
            return true;
        }
        bool ok = false;
        const int number = keys.value(0).toInt(&ok);
        if (!ok || keys.size() != 1 || number < spec.min || number > spec.max) {
            return refuse(QStringLiteral("the number chosen is not on offer; resolve it by hand"));
        }
        numbers.append(number);
    }

    QStringList chosen;
    for (int i = 0; i < choosers.size(); ++i) {
        chosen.append(QStringLiteral("%1:%2").arg(choosers.at(i)->getPlayerId()).arg(numbers.at(i)));
    }
    rules::ScriptAbility marker = link;
    marker.params.append({markerParam(), chosen.join(QLatin1Char(','))});
    chain.append(marker);

    const int lowest = *std::min_element(numbers.cbegin(), numbers.cend());
    const int highest = *std::max_element(numbers.cbegin(), numbers.cend());
    if (linkSpec.rememberHighest().trimmed() == QLatin1String("True")) {
        QList<Server_Player *> top;
        for (int i = 0; i < choosers.size(); ++i) {
            if (numbers.at(i) == highest) {
                top.append(choosers.at(i));
            }
        }
        remember(top);
    }
    const QString matched =
        linkSpec.named(lowest == highest ? QStringLiteral("MatchedAbility") : QStringLiteral("UnmatchedAbility"))
            .trimmed();
    if (!matched.isEmpty()) {
        const rules::ScriptAbility sub = rules::ScriptAbility::parse(face.svars.value(matched));
        if (!sub.isValid()) {
            return refuse(QStringLiteral("this choice's result can't be read; resolve it by hand"));
        }
        spliceLink(sub);
        if (halted) {
            return true;
        }
    }
    QList<Pass> passes;
    const auto add = [&](const QString &param, auto &&qualifies) {
        const QString key = rules::SecretNumberLinkSpec(link).named(param).trimmed();
        for (int i = 0; !key.isEmpty() && i < choosers.size(); ++i) {
            if (qualifies(numbers.at(i))) {
                passes.append({choosers.at(i), key, numbers.at(i)});
            }
        }
    };
    add(QStringLiteral("ChooseNumberSubAbility"), [](int) { return true; });
    add(QStringLiteral("Highest"), [&](int n) { return n == highest; });
    add(QStringLiteral("Lowest"), [&](int n) { return n == lowest; });
    add(QStringLiteral("NotLowest"), [&](int n) { return n != lowest; });
    splicePasses(passes);
    return true;
}

} // namespace secretnumberexpand

#endif
