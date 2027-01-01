// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "cost_words.h"

#include "rules_primitives.h"

#include <QHash>
#include <QRegularExpression>
#include <QStringList>
#include <algorithm>
#include <functional>

namespace rules
{

namespace
{

using RE = QRegularExpression;

bool matches(const QString &text, const RE &re)
{
    return re.match(text).hasMatch();
}

QString
replaceEach(const QString &text, const RE &re, const std::function<QString(const QRegularExpressionMatch &)> &to)
{
    QString out;
    qsizetype done = 0;
    for (auto it = re.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        out += text.mid(done, match.capturedStart() - done) + to(match);
        done = match.capturedEnd();
    }
    return out + text.mid(done);
}

QString lowerFirst(const QString &text)
{
    return text.left(1).toLower() + text.mid(1);
}

QString upperFirst(const QString &text)
{
    return text.left(1).toUpper() + text.mid(1);
}

/// `ChosenColorSource_Now` → `chosen color source now`: the last resort for a word not known here.
QString spaced(QString word)
{
    static const RE camel(QStringLiteral("([a-z\\d])([A-Z])"));
    word.replace(QLatin1Char('_'), QLatin1Char(' '));
    word.replace(camel, QStringLiteral("\\1 \\2"));
    return word.trimmed().toLower();
}

bool isSelf(const QString &selector)
{
    static const RE self(QStringLiteral("\\A(?:CARDNAME|NICKNAME|OriginalHost|Card\\.Self)\\z"));
    return matches(selector, self);
}

/// Types that cards write in lower case; every other type (Goblin, Food) keeps its capital.
bool isLowerCaseType(const QString &word)
{
    static const QStringList types = {
        QStringLiteral("artifact"),     QStringLiteral("battle"),  QStringLiteral("card"),  QStringLiteral("creature"),
        QStringLiteral("enchantment"),  QStringLiteral("instant"), QStringLiteral("land"),  QStringLiteral("permanent"),
        QStringLiteral("planeswalker"), QStringLiteral("sorcery"), QStringLiteral("spell"),
    };
    return types.contains(word);
}

QString typeWord(const QString &type)
{
    const QString lower = type.toLower();
    return isLowerCaseType(lower) ? lower : type;
}

bool startsUpper(const QString &word)
{
    return !word.isEmpty() && word.at(0) >= QLatin1Char('A') && word.at(0) <= QLatin1Char('Z');
}

bool isTypeWord(const QString &word)
{
    return isLowerCaseType(word) || startsUpper(word);
}

const QHash<QString, QString> &adjectives()
{
    static const QHash<QString, QString> words = [] {
        QHash<QString, QString> all = {
            {QStringLiteral("Colorless"), QStringLiteral("colorless")},
            {QStringLiteral("MultiColor"), QStringLiteral("multicolored")},
            {QStringLiteral("Legendary"), QStringLiteral("legendary")},
            {QStringLiteral("Snow"), QStringLiteral("snow")},
            {QStringLiteral("Basic"), QStringLiteral("basic")},
            {QStringLiteral("Historic"), QStringLiteral("historic")},
            {QStringLiteral("tapped"), QStringLiteral("tapped")},
            {QStringLiteral("untapped"), QStringLiteral("untapped")},
            {QStringLiteral("attacking"), QStringLiteral("attacking")},
            {QStringLiteral("blocking"), QStringLiteral("blocking")},
            {QStringLiteral("unblocked"), QStringLiteral("unblocked")},
            {QStringLiteral("modified"), QStringLiteral("modified")},
            {QStringLiteral("faceDown"), QStringLiteral("face-down")},
            {QStringLiteral("IsSuspected"), QStringLiteral("suspected")},
            {QStringLiteral("suspended"), QStringLiteral("suspended")},
            {QStringLiteral("warped"), QStringLiteral("warped")},
            {QStringLiteral("EnchantedBy"), QStringLiteral("enchanted")},
            {QStringLiteral("Attached"), QStringLiteral("attached")},
            {QStringLiteral("!token"), QStringLiteral("nontoken")},
            {QStringLiteral("!attacking"), QStringLiteral("nonattacking")},
            {QStringLiteral("!blocking"), QStringLiteral("nonblocking")},
        };
        for (const QString &colour : wubrgNames()) {
            all.insert(colour, colour.toLower());
        }
        return all;
    }();
    return words;
}

QString pluralWord(const QString &word)
{
    static const RE unchanged(QStringLiteral("\\A(?:merfolk|kithkin|eldrazi|samurai|myr|squid|sheep)\\z"),
                              RE::CaseInsensitiveOption);
    static const RE already(QStringLiteral("[^aeiou]s\\z|ies\\z|es\\z"), RE::CaseInsensitiveOption);
    static const RE ves(QStringLiteral("(?:el|dwar|wol)f\\z"), RE::CaseInsensitiveOption);
    static const RE ies(QStringLiteral("\\Asorcery\\z|[^aeiou]y\\z"), RE::CaseInsensitiveOption);
    static const RE es(QStringLiteral("(?:s|x|ch|sh)\\z"), RE::CaseInsensitiveOption);
    if (matches(word, unchanged) || matches(word, already)) {
        return word;
    }
    if (matches(word, ves)) {
        return word.chopped(1) + QStringLiteral("ves");
    }
    if (matches(word, ies)) {
        return word.chopped(1) + QStringLiteral("ies");
    }
    return word + (matches(word, es) ? QStringLiteral("es") : QStringLiteral("s"));
}

/// Splits a noun phrase before the words that describe it: "creature | with defender".
std::pair<QString, QString> splitHead(const QString &text)
{
    static const RE tail(QStringLiteral(
        " (?:that|with|without|named|other than|attached|exiled|of|from|on|in|you|an opponent|your)\\b"));
    const qsizetype at = text.indexOf(tail);
    return at < 0 ? std::make_pair(text, QString()) : std::make_pair(text.left(at), text.mid(at));
}

/// "artifact or creature" → "artifacts or creatures"; already plural words stay as they are.
QString pluralPhrase(const QString &text)
{
    static const RE cardsHead(QStringLiteral(" cards?\\z"));
    static const RE noun(QStringLiteral("([A-Za-z-]+)(?=,| or | and |\\z)"));
    const auto [head, rest] = splitHead(text);
    if (matches(head, cardsHead)) {
        return QString(head).replace(cardsHead, QStringLiteral(" cards")) + rest;
    }
    return replaceEach(head, noun,
                       [](const QRegularExpressionMatch &match) {
                           const QString word = match.captured(1);
                           return word == QLatin1String("or") || word == QLatin1String("and") ? word : pluralWord(word);
                       }) +
           rest;
}

QStringList costTokens(const QString &cost)
{
    QStringList tokens;
    QString token;
    int depth = 0;
    for (const QChar ch : cost) {
        if (ch == QLatin1Char('<')) {
            ++depth;
        } else if (ch == QLatin1Char('>')) {
            depth = qMax(0, depth - 1);
        }
        if (depth == 0 && ch.isSpace()) {
            tokens.append(token);
            token.clear();
        } else {
            token.append(ch);
        }
    }
    tokens.append(token);
    tokens.removeAll(QString());
    return tokens;
}

/// `BP` → `{B/P}`, `2W` → `{2/W}`; empty when @p token is not one symbol with a choice.
QString choiceSymbol(const QString &token)
{
    static const RE choice(QStringLiteral("\\A[2WUBRGCP](?:/?[WUBRGCP]){1,2}\\z"));
    if (!matches(token, choice)) {
        return {};
    }
    QStringList sides;
    int phyrexian = 0;
    for (const QChar letter : token) {
        if (letter == QLatin1Char('P')) {
            ++phyrexian;
        } else if (letter != QLatin1Char('/')) {
            sides.append(QString(letter));
        }
    }
    const bool isChoice =
        phyrexian == 1 ? sides.join(QString()) != QLatin1String("2") : phyrexian == 0 && sides.size() == 2;
    if (!isChoice) {
        return {};
    }
    if (phyrexian) {
        sides.append(QStringLiteral("P"));
    }
    return QLatin1Char('{') + sides.join(QLatin1Char('/')) + QLatin1Char('}');
}

/// The braced symbol for a mana token; empty when it is not mana.
QString manaSymbol(const QString &token)
{
    static const RE braced(QStringLiteral("\\A(?:\\{[^{}]+\\})+\\z"));
    static const RE plain(QStringLiteral("\\A(?:\\d+|[WUBRGCSXYZ])\\z"));
    if (matches(token, braced)) {
        return token;
    }
    if (matches(token, plain)) {
        return QLatin1Char('{') + token + QLatin1Char('}');
    }
    return choiceSymbol(token);
}

struct Amount
{
    enum Kind
    {
        One,
        Many,
        All,
        AnyNumber,
        OneOrMore
    };
    QString value;
    bool plural;
    Kind kind;
};

Amount amountOf(const QString &raw)
{
    static const RE oneOrMore(QStringLiteral("\\AX?1\\+\\z"));
    static const RE literal(QStringLiteral("\\A(?:\\d+|[A-Z])\\z"));
    const QString text = raw.trimmed();
    if (text == QLatin1String("1")) {
        return {text, false, Amount::One};
    }
    if (text == QLatin1String("All") || text == QLatin1String("Any")) {
        return {text, true, text == QLatin1String("All") ? Amount::All : Amount::AnyNumber};
    }
    if (matches(text, oneOrMore)) {
        return {QStringLiteral("X"), true, Amount::OneOrMore};
    }
    // A script variable with its own name (`ConvertedManaCost`) is worked out by the server: the reader sees an X.
    return {matches(text, literal) ? text : QStringLiteral("X"), true, Amount::Many};
}

struct ThingOptions
{
    bool cards = false;      // the cost takes cards: "creature card", not "creature"
    QString state;           // "untapped" or "tapped": the state the thing must be in
    bool controller = false; // say whose it is ("a land you control")
};

QString cardNoun(bool plural)
{
    return plural ? QStringLiteral("cards") : QStringLiteral("card");
}

QString article(const QString &what, const char *pattern)
{
    return matches(what, RE(QLatin1String(pattern), RE::CaseInsensitiveOption)) ? QStringLiteral("an")
                                                                                : QStringLiteral("a");
}

QString amountWords(Amount::Kind kind, const QString &amount, const QString &what)
{
    switch (kind) {
        case Amount::All:
            return QStringLiteral("all ") + what;
        case Amount::AnyNumber:
            return QStringLiteral("any number of ") + what;
        case Amount::OneOrMore:
            return QStringLiteral("one or more ") + what;
        default:
            return amount + QLatin1Char(' ') + what;
    }
}

/// The words for one cost, for one card.
class CostWriter
{
public:
    explicit CostWriter(const QString &cardName) : cardName(cardName)
    {
    }

    QString self() const
    {
        return cardName.isEmpty() ? QStringLiteral("this card") : cardName;
    }

    /// Puts the card's name where a script's words say CARDNAME.
    QString named(const QString &text) const
    {
        static const RE name(QStringLiteral("\\b(?:CARDNAME|NICKNAME|OriginalHost)\\b"));
        return replaceEach(text, name, [this](const QRegularExpressionMatch &) { return self(); });
    }

    /// The noun phrase for a selector, without its article: `Creature.Other+Red;Artifact` → "red creature or
    /// artifact".
    QString selector(const QString &text, bool plural, bool cards) const
    {
        static const RE capitalised(QStringLiteral("\\A[A-Z][a-z]+\\z"));
        static const RE silent(QStringLiteral(
            "\\A(?:YouCtrl|YouOwn|OppCtrl|OppOwn|YouDontCtrl|token|Other|StrictlyOther|inZone.*|IsRemembered|"
            "NotDefined.*)\\z"));
        QStringList after;
        bool hasCardNoun = false;
        QStringList nouns;
        for (const QString &alternative : text.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
            const qsizetype dot = alternative.indexOf(QLatin1Char('.'));
            const QStringList base = (dot < 0 ? alternative : alternative.left(dot)).split(QLatin1Char('+'));
            QStringList qualifiers = base.mid(1);
            if (dot >= 0) {
                qualifiers += alternative.mid(dot + 1).split(QLatin1Char('+'));
            }
            QStringList before;
            QString noun = typeWord(base.first());
            if (noun == QLatin1String("card") && !cards) {
                noun = QStringLiteral("permanent");
            }
            if (!isLowerCaseType(noun) && !matches(base.first(), capitalised)) {
                noun = spaced(base.first());
            }
            for (const QString &qualifier : qualifiers) {
                if (matches(qualifier, silent)) {
                    continue;
                }
                const QString tail = suffix(qualifier);
                const QString word = tail.isEmpty() ? adjective(qualifier) : QString();
                if (!tail.isEmpty()) {
                    if (!after.contains(tail)) {
                        after.append(tail);
                    }
                } else if (word.isEmpty()) {
                    QString unknown = qualifier;
                    if (unknown.startsWith(QLatin1Char('!'))) {
                        unknown = QStringLiteral("not ") + unknown.mid(1);
                    }
                    const QString note = QLatin1Char('(') + spaced(unknown) + QLatin1Char(')');
                    if (!after.contains(note)) {
                        after.append(note);
                    }
                } else if (startsUpper(noun) && startsUpper(word)) {
                    noun += QLatin1Char(' ') + word; // Eldrazi Spawn
                } else {
                    before.append(word);
                }
            }
            if (qualifiers.contains(QStringLiteral("token"))) {
                noun = noun == QLatin1String("card") || noun == QLatin1String("permanent")
                           ? QStringLiteral("token")
                           : noun + QStringLiteral(" token");
            }
            if (noun == QLatin1String("permanent") && std::any_of(before.cbegin(), before.cend(), startsUpper)) {
                noun = before.takeLast(); // Card.Eldrazi+Scion: the last subtype is the noun
            }
            hasCardNoun = hasCardNoun || noun == QLatin1String("card") || noun == QLatin1String("token") ||
                          noun == QLatin1String("spell");
            // Colours and the like come before a card type: "black artifact creature".
            std::stable_sort(before.begin(), before.end(),
                             [](const QString &a, const QString &b) { return !isTypeWord(a) && isTypeWord(b); });
            before.append(noun);
            nouns.append(before.join(QLatin1Char(' ')));
        }
        const bool asCards = cards && !hasCardNoun;
        QStringList words;
        for (const QString &noun : nouns) {
            words.append(plural && !asCards ? pluralPhrase(noun) : noun);
        }
        words = {words.join(QStringLiteral(" or "))};
        if (asCards) {
            words.append(cardNoun(plural));
        }
        words += after;
        return words.join(QLatin1Char(' '));
    }

    /// What a cost takes, with its amount: "a creature", "another artifact", "2 lands", "this artifact".
    QString thing(const QString &amountText,
                  const QString &sel,
                  const QString &rawDescription,
                  const ThingOptions &options = {}) const
    {
        static const RE hasNamed(QStringLiteral("\\bnamed\\b"));
        static const RE capitals(QStringLiteral("\\b(?:Creature|Land|White|Snow|Control)\\b"));
        static const RE triggered(QStringLiteral("\\.(?:Triggered(?:Source|Card|NewCard)s?|targetedBy|AttachedBy)\\b"));
        static const RE ownLead(
            QStringLiteral("\\A(?:this|that|the|enchanted|targeted|your|two|three|any number of|one or more)\\b"),
            RE::CaseInsensitiveOption);
        static const RE topOfGrave(QStringLiteral("\\.TopGraveyard(\\w*)\\z"));
        static const RE tappedWord(QStringLiteral("\\b(?:un)?tapped\\b"));
        static const RE controlWord(QStringLiteral("\\b(?:control|controls|own)\\b"));
        static const RE opponents(QStringLiteral("\\.(?:.*\\+)?(?:OppCtrl|YouDontCtrl)"));
        static const RE otherLead(QStringLiteral("\\A(?:an )?(?:an)?other\\b"), RE::CaseInsensitiveOption);
        static const RE otherSelector(QStringLiteral("[.+](?:Strictly)?Other\\b"));

        const QString trimmed = rawDescription.trimmed();
        const QString description =
            named(matches(trimmed, hasNamed) ? trimmed
                                             : replaceEach(trimmed, capitals, [](const QRegularExpressionMatch &match) {
                                                   return match.captured().toLower();
                                               }));
        if (isSelf(sel)) {
            const QString own = named(trimmed);
            return own.isEmpty() ? self() : own;
        }
        if (matches(description, ownLead)) {
            return lowerFirst(description);
        }
        if (matches(sel, triggered) && description.isEmpty()) {
            return QStringLiteral("that ") + selector(sel.section(QLatin1Char('.'), 0, 0), false, options.cards);
        }
        if (sel == QLatin1String("LastDrawn")) {
            return QStringLiteral("the last card you drew this turn");
        }
        const Amount amount = amountOf(sel == QLatin1String("All") ? QStringLiteral("All") : amountText);
        if (sel == QLatin1String("SameColor")) {
            return amount.value + QStringLiteral(" cards that share a color");
        }
        const QRegularExpressionMatch top = topOfGrave.match(sel);
        if (top.hasMatch() && description.isEmpty()) {
            const QString type = top.captured(1).isEmpty() ? QStringLiteral("Card") : top.captured(1);
            return QStringLiteral("the top ") + selector(type, false, true) + QStringLiteral(" of your graveyard");
        }
        QString what = !description.isEmpty()
                           ? described(description, amount.plural, options.cards)
                           : selector(sel == QLatin1String("All") || sel.isEmpty() ? QStringLiteral("Card") : sel,
                                      amount.plural, options.cards);
        if (!options.state.isEmpty() && !matches(what, tappedWord)) {
            what = options.state + QLatin1Char(' ') + what;
        }
        if (options.controller && !matches(what, controlWord)) {
            const auto [head, rest] = splitHead(what);
            what = head + QLatin1Char(' ') +
                   (matches(sel, opponents) ? QStringLiteral("an opponent controls") : QStringLiteral("you control")) +
                   rest;
        }
        bool other = !description.isEmpty();
        if (other) {
            other = matches(description, otherLead);
        } else {
            const QStringList alternatives = sel.split(QLatin1Char(';'));
            other = std::all_of(alternatives.cbegin(), alternatives.cend(),
                                [](const QString &alternative) { return matches(alternative, otherSelector); });
        }
        if (amount.kind == Amount::One) {
            if (other) {
                return QStringLiteral("another ") + what;
            }
            return article(what, "\\A(?:[aeio]|u(?!ni))") + QLatin1Char(' ') + what;
        }
        return amountWords(amount.kind, amount.value, other ? QStringLiteral("other ") + what : what);
    }

    /// The parts of a whole cost: its mana first, then the rest in the order written.
    QStringList parts(const QStringList &tokens) const
    {
        static const RE partToken(QStringLiteral("\\A([A-Za-z]+)<([\\s\\S]*?)>?\\z"));
        static const RE hidden(QStringLiteral("\\A(?:Mandatory|XMin\\d+|XCantBe0)\\z"));
        static const RE tapSymbol(QStringLiteral("\\A\\{[TQ]\\}\\z"));
        QString mana;
        QStringList other;
        for (const QString &token : tokens) {
            const QString symbol = manaSymbol(token);
            const QRegularExpressionMatch match = partToken.match(token);
            if (token == QLatin1String("T") || token == QLatin1String("Q")) {
                other.append(QLatin1Char('{') + token + QLatin1Char('}'));
            } else if (!symbol.isEmpty()) {
                if (matches(symbol, tapSymbol)) {
                    other.append(symbol);
                } else {
                    mana += symbol;
                }
            } else if (match.hasMatch()) {
                other.append(part(match.captured(1), match.captured(2)));
            } else if (!matches(token, hidden)) {
                other.append(token == QLatin1String("Forage") ? QStringLiteral("Forage") : upperFirst(spaced(token)));
            }
        }
        if (!mana.isEmpty()) {
            other.prepend(mana);
        }
        return other;
    }

private:
    /// The words for a type or qualifier such as `nonLand` or `Legendary`; empty when not known.
    static QString adjective(const QString &qualifier)
    {
        static const RE negated(QStringLiteral("\\Anon([A-Z][a-z]+)\\z"));
        static const RE type(QStringLiteral("\\A[A-Z][a-z]+\\z"));
        if (adjectives().contains(qualifier)) {
            return adjectives().value(qualifier);
        }
        const QRegularExpressionMatch match = negated.match(qualifier);
        if (match.hasMatch()) {
            const QString base = match.captured(1);
            const QString word = adjectives().contains(base) ? adjectives().value(base) : typeWord(base);
            return (startsUpper(word) ? QStringLiteral("non-") : QStringLiteral("non")) + word;
        }
        return matches(qualifier, type) ? typeWord(qualifier) : QString();
    }

    /// The words that follow the noun; empty when the qualifier is not one of these.
    QString suffix(const QString &qualifier) const
    {
        static const RE name(QStringLiteral("\\Anamed([\\s\\S]+)\\z"));
        static const RE stat(
            QStringLiteral("\\A(?:with)?(cmc|power|toughness|TotalCMC|TotalPower)(EQ|GE|LE|GT|LT)(\\w+)\\z"));
        static const RE keyword(QStringLiteral("\\Awith([A-Z][a-z]+)\\z"));
        if (const QRegularExpressionMatch match = name.match(qualifier); match.hasMatch()) {
            return QStringLiteral("named ") + match.captured(1);
        }
        if (const QRegularExpressionMatch match = stat.match(qualifier); match.hasMatch()) {
            // "Greater than 3" reads as "4 or greater"; with an X there is no number to raise.
            bool number = false;
            const int value = match.captured(3).toInt(&number);
            const QString compare = match.captured(2);
            const int strict = compare == QLatin1String("GT") ? 1 : compare == QLatin1String("LT") ? -1 : 0;
            if (strict != 0 && !number) {
                return {};
            }
            QString statName = lowerFirst(match.captured(1));
            if (statName == QLatin1String("cmc")) {
                statName = QStringLiteral("mana value");
            } else if (statName == QLatin1String("totalCMC")) {
                statName = QStringLiteral("total mana value");
            } else if (statName == QLatin1String("totalPower")) {
                statName = QStringLiteral("total power");
            }
            QString words = QStringLiteral("with ") + statName + QLatin1Char(' ') +
                            (strict == 0 ? match.captured(3) : QString::number(value + strict));
            if (strict == 1 || compare == QLatin1String("GE")) {
                words += QStringLiteral(" or greater");
            } else if (strict == -1 || compare == QLatin1String("LE")) {
                words += QStringLiteral(" or less");
            }
            return words;
        }
        if (qualifier == QLatin1String("WithDifferentNames")) {
            return QStringLiteral("with different names");
        }
        if (qualifier == QLatin1String("WithSameName")) {
            return QStringLiteral("with the same name");
        }
        if (qualifier == QLatin1String("ChosenType")) {
            return QStringLiteral("of the chosen type");
        }
        if (qualifier == QLatin1String("ExiledWithSource")) {
            return QStringLiteral("exiled with ") + self();
        }
        if (const QRegularExpressionMatch match = keyword.match(qualifier); match.hasMatch()) {
            return QStringLiteral("with ") + match.captured(1).toLower();
        }
        return {};
    }

    /// The words a script wrote for what a cost takes, in the number the cost needs and without the article.
    QString described(const QString &description, bool plural, bool cards) const
    {
        static const RE cardWord(QStringLiteral("\\bcard"));
        static const RE select(QStringLiteral("\\Aselect "), RE::CaseInsensitiveOption);
        static const RE lead(QStringLiteral("\\A(?:an? (?:other )?|another |other )(?=\\S)"),
                             RE::CaseInsensitiveOption);
        static const RE onlyOther(QStringLiteral("\\Aother\\z"), RE::CaseInsensitiveOption);
        static const RE cardNouns(QStringLiteral("\\b(?:cards?|spells?|tokens?)\\b"));
        QString text = description;
        text.replace(QStringLiteral("(s)"),
                     plural && !(cards && !matches(description, cardWord)) ? QStringLiteral("s") : QString());
        text.remove(select);
        text.remove(lead);
        if (matches(text, onlyOther)) {
            text.clear();
        }
        if (cards && !matches(text, cardNouns)) {
            const auto [head, rest] = splitHead(text);
            text = (head + QLatin1Char(' ') + cardNoun(plural) + rest).trimmed();
        }
        return plural ? pluralPhrase(text) : text;
    }

    QString counters(const QString &amountText, const QString &type) const
    {
        static const RE ptCounter(QStringLiteral("\\A([PM])(\\d+)([PM])(\\d+)\\z"));
        const Amount amount = amountOf(amountText);
        const auto sign = [](const QString &letter) {
            return letter == QLatin1String("P") ? QStringLiteral("+") : QStringLiteral("-");
        };
        QString name;
        if (const QRegularExpressionMatch match = ptCounter.match(type); match.hasMatch()) {
            name = sign(match.captured(1)) + match.captured(2) + QLatin1Char('/') + sign(match.captured(3)) +
                   match.captured(4);
        } else if (type != QLatin1String("Any")) {
            name = spaced(type.toLower());
        }
        const QString what = (name.isEmpty() ? QString() : name + QLatin1Char(' ')) +
                             (amount.plural ? QStringLiteral("counters") : QStringLiteral("counter"));
        return amount.kind == Amount::One ? article(what, "\\A[aeio]") + QLatin1Char(' ') + what
                                          : amountWords(amount.kind, amount.value, what);
    }

    /// `Mana<...>`'s and `AddMana<...>`'s symbols.
    static QString mana(const QString &cost)
    {
        QString out;
        for (const QString &token : costTokens(cost)) {
            const QString symbol = manaSymbol(token);
            out += symbol.isEmpty() ? token : symbol;
        }
        return out;
    }

    /// The words for one `Kind<...>` token.
    QString part(const QString &kind, const QString &content) const
    {
        static const RE graveyardWord(QStringLiteral("graveyard"));
        static const RE topGraveyard(QStringLiteral("TopGraveyard"));
        static const RE yourself(QStringLiteral("\\A(?:You|Player\\.Activator)?\\z"));
        static const RE digits(QStringLiteral("\\A\\d+\\z"));
        static const RE amountLike(QStringLiteral("\\A(?:\\d+\\+?|[A-Z]\\d?\\+?|All|Any)\\z"));

        // Everything after the second slash is the description, which may hold slashes of its own ("and/or").
        const QStringList args = content.split(QLatin1Char('/'));
        const QString first = args.value(0);
        const QString sel = args.value(1);
        const QStringList rest = args.mid(2);
        const QString description = rest.join(QLatin1Char('/'));
        const Amount amount = amountOf(first);
        const QString &value = amount.value;
        const bool ownCard = isSelf(sel);
        const auto thingWith = [&](const ThingOptions &options) { return thing(first, sel, description, options); };
        const bool ownersPlural = !ownCard && amount.plural;
        /// Descriptions sometimes say the zone themselves.
        const auto fromGrave = [&](const QString &form) {
            const QString what = thingWith({true, {}, false});
            if (matches(description, graveyardWord) || matches(sel, topGraveyard)) {
                return QStringLiteral("Exile ") + what;
            }
            return form.arg(what);
        };
        const auto who = [&sel](const QString &otherwise) {
            return sel.contains(QLatin1String("Opponent")) ? QStringLiteral("An opponent") : otherwise;
        };
        const auto kindIs = [&kind](const char *name) { return kind == QLatin1String(name); };

        if (kindIs("Sac")) {
            return QStringLiteral("Sacrifice ") + thingWith({});
        }
        if (kindIs("Discard")) {
            if (sel == QLatin1String("Hand")) {
                return QStringLiteral("Discard your hand");
            }
            if (sel == QLatin1String("Random")) {
                return QStringLiteral("Discard %1 at random")
                    .arg(thing(first, QStringLiteral("Card"), description, {true, {}, false}));
            }
            return QStringLiteral("Discard ") + thingWith({true, {}, false});
        }
        if (kindIs("PayLife")) {
            QStringList words = QStringList{sel} + rest;
            words.removeAll(QString());
            return words.isEmpty() ? QStringLiteral("Pay %1 life").arg(value)
                                   : QStringLiteral("Pay ") + named(words.join(QLatin1Char('/')));
        }
        if (kindIs("PayEnergy")) {
            return QStringLiteral("Pay %1 energy").arg(value);
        }
        if (kindIs("SubCounter") || kindIs("AddCounter")) {
            const bool add = kindIs("AddCounter");
            const QString holder = rest.value(0);
            if (sel == QLatin1String("LOYALTY") && holder.isEmpty()) {
                if (first == QLatin1String("0")) {
                    return QStringLiteral("0");
                }
                return (add ? QStringLiteral("+") : QStringLiteral("\u2212")) + value;
            }
            // A fifth field lists zones (`.../Battlefield,Exile`), which the description already says.
            QString what = self();
            if (!holder.isEmpty()) {
                static const RE counterOn(QStringLiteral("\\A.* counter on "));
                what = thing(QStringLiteral("1"), holder, QString(rest.value(1)).remove(counterOn), {false, {}, true});
            }
            return add ? QStringLiteral("Put %1 on %2").arg(counters(first, sel), what)
                       : QStringLiteral("Remove %1 from %2").arg(counters(first, sel), what);
        }
        if (kindIs("AddCounterYou")) {
            return QStringLiteral("Get ") + counters(first, sel);
        }
        if (kindIs("RemoveAnyCounter")) {
            const QString holder = rest.value(0);
            const QString removed = counters(first, sel);
            // One counter comes from one permanent; several may come from several.
            const bool among = amount.plural && !isSelf(holder);
            QString what = thing(among ? QStringLiteral("Any") : QStringLiteral("1"), holder,
                                 rest.mid(1).join(QLatin1Char('/')), {false, {}, true});
            if (!among) {
                return QStringLiteral("Remove %1 from %2").arg(removed, what);
            }
            if (what.startsWith(QLatin1String("any number of "))) {
                what = what.mid(14);
            }
            return QStringLiteral("Remove %1 from among %2").arg(removed, what);
        }
        if (kindIs("tapXType")) {
            return QStringLiteral("Tap ") + thingWith({false, QStringLiteral("untapped"), true});
        }
        if (kindIs("untapYType")) {
            return QStringLiteral("Untap ") + thingWith({false, QStringLiteral("tapped"), true});
        }
        if (kindIs("Exile")) {
            return QStringLiteral("Exile ") + thingWith({false, {}, true});
        }
        if (kindIs("ExileFromGrave")) {
            return fromGrave(QStringLiteral("Exile %1 from your graveyard"));
        }
        if (kindIs("ExileSameGrave")) {
            return fromGrave(QStringLiteral("Exile %1 from a single graveyard"));
        }
        if (kindIs("ExileAnyGrave")) {
            return fromGrave(QStringLiteral("Exile %1 from a graveyard"));
        }
        if (kindIs("ExileFromHand")) {
            return QStringLiteral("Exile %1 from your hand").arg(thingWith({true, {}, false}));
        }
        if (kindIs("ExileFromStack")) {
            return QStringLiteral("Exile %1 from the stack").arg(thingWith({}));
        }
        if (kindIs("ExileFromTop")) {
            return QStringLiteral("Exile the top %1 of your library")
                .arg(amount.plural ? value + QStringLiteral(" cards") : QStringLiteral("card"));
        }
        if (kindIs("ExileCtrlOrGrave")) {
            return QStringLiteral("Exile %1 from the battlefield or your graveyard").arg(thingWith({}));
        }
        if (kindIs("ExiledMoveToGrave")) {
            return QStringLiteral("Put %1 from exile into %2")
                .arg(thingWith({true, {}, false}), ownersPlural ? QStringLiteral("their owners' graveyards")
                                                                : QStringLiteral("its owner's graveyard"));
        }
        if (kindIs("Return")) {
            return QStringLiteral("Return %1 to %2")
                .arg(thingWith({false, {}, true}),
                     ownersPlural ? QStringLiteral("their owners' hands") : QStringLiteral("its owner's hand"));
        }
        if (kindIs("PutCardToLibFromHand") || kindIs("PutCardToLibFromGrave") || kindIs("PutCardToLibFromSameGrave") ||
            kindIs("PutCardToLibFromBattlefield")) {
            // `amount/position/selector/description`: position 0 is the top of the library, -1 the bottom.
            const QString holder = rest.isEmpty() ? QStringLiteral("Card") : rest.first();
            const QString zone = kind.mid(int(qstrlen("PutCardToLibFrom")));
            QString from = QStringLiteral("the battlefield");
            if (zone == QLatin1String("Hand")) {
                from = QStringLiteral("your hand");
            } else if (zone == QLatin1String("Grave")) {
                from = QStringLiteral("your graveyard");
            } else if (zone == QLatin1String("SameGrave")) {
                from = QStringLiteral("a single graveyard");
            }
            return QStringLiteral("Put %1 from %2 on the %3 of %4")
                .arg(thing(first, holder, rest.mid(1).join(QLatin1Char('/')),
                           {zone != QLatin1String("Battlefield"), {}, false}),
                     from, sel == QLatin1String("0") ? QStringLiteral("top") : QStringLiteral("bottom"),
                     !isSelf(holder) && amount.plural ? QStringLiteral("their owners' libraries")
                                                      : QStringLiteral("its owner's library"));
        }
        if (kindIs("Reveal")) {
            if (sel == QLatin1String("Hand")) {
                return QStringLiteral("Reveal your hand");
            }
            const QString what = thingWith({true, {}, false});
            return ownCard ? QStringLiteral("Reveal ") + what : QStringLiteral("Reveal %1 from your hand").arg(what);
        }
        if (kindIs("RevealFromExile")) {
            return QStringLiteral("Reveal %1 from exile").arg(thingWith({true, {}, false}));
        }
        if (kindIs("RevealChosen")) {
            return QStringLiteral("Reveal the chosen ") + (sel.isEmpty() ? spaced(first) : sel);
        }
        if (kindIs("RevealOrChoose")) {
            return QStringLiteral("Reveal %1 from your hand or choose one you control")
                .arg(thingWith({true, {}, false}));
        }
        if (kindIs("Behold")) {
            return QStringLiteral("Behold ") + thingWith({});
        }
        if (kindIs("BeholdExile")) {
            return QStringLiteral("Behold %1 and exile it").arg(thingWith({}));
        }
        if (kindIs("ChooseCard")) {
            return QStringLiteral("Choose ") + thingWith({});
        }
        if (kindIs("ChooseCreatureType")) {
            return QStringLiteral("Choose a creature type");
        }
        const QString drawn = amount.plural ? value + QStringLiteral(" cards") : QStringLiteral("a card");
        if (kindIs("Draw")) {
            return matches(sel, yourself) ? QStringLiteral("Draw ") + drawn
                                          : who(QStringLiteral("That player")) + QStringLiteral(" draws ") + drawn;
        }
        if (kindIs("GainLife")) {
            const QString otherwise =
                sel.contains(QLatin1String("Other")) ? QStringLiteral("Another player") : QStringLiteral("That player");
            return QStringLiteral("%1 gains %2 life").arg(who(otherwise), value);
        }
        if (kindIs("Mill")) {
            return QStringLiteral("Mill ") + drawn;
        }
        if (kindIs("Exert")) {
            return QStringLiteral("Exert ") + thingWith({});
        }
        if (kindIs("Waterbend")) {
            return QStringLiteral("Waterbend {%1}").arg(value);
        }
        if (kindIs("Blight")) {
            return QStringLiteral("Blight ") + value;
        }
        if (kindIs("CollectEvidence")) {
            return QStringLiteral("Collect evidence ") + value;
        }
        if (kindIs("DamageYou")) {
            return QStringLiteral("%1 deals %2 damage to you").arg(self(), value);
        }
        if (kindIs("GainControl")) {
            return QStringLiteral("Gain control of ") + thingWith({false, {}, true});
        }
        if (kindIs("Unattach")) {
            QStringList words = QStringList{sel} + rest;
            words.removeAll(QString());
            return QStringLiteral("Unattach ") + (words.isEmpty() ? self() : named(words.join(QLatin1Char('/'))));
        }
        if (kindIs("FlipCoin")) {
            return QStringLiteral("Flip ") +
                   (amount.plural ? value + QStringLiteral(" coins") : QStringLiteral("a coin"));
        }
        if (kindIs("RollDice")) {
            return amount.plural ? QStringLiteral("Roll %1 d%2").arg(value, sel) : QStringLiteral("Roll a d") + sel;
        }
        if (kindIs("Mana")) {
            return QStringLiteral("Pay ") + mana(content.section(QLatin1Char('\\'), 0, 0));
        }
        if (kindIs("AddMana")) {
            return QStringLiteral("Add ") + mana(sel);
        }
        // A kind not known here still reads as words: its own name, then what it takes.
        QString what;
        if (sel.isEmpty()) {
            what = matches(first, digits) || first.isEmpty() ? first : spaced(first);
        } else if (matches(first, amountLike)) {
            what = thingWith({});
        } else {
            what = spaced(named(QString(content).replace(QLatin1Char('/'), QLatin1Char(' '))));
        }
        return (upperFirst(spaced(kind)) + QLatin1Char(' ') + what).trimmed();
    }

    QString cardName;
};

} // namespace

QString costInWords(const QString &costText, const QString &cardName)
{
    const QStringList tokens = costTokens(costText);
    // Lower-case words mean the cost is already written out ("Sacrifice a creature").
    const bool written = std::any_of(tokens.cbegin(), tokens.cend(), [](const QString &token) {
        return !token.isEmpty() && token.at(0) >= QLatin1Char('a') && token.at(0) <= QLatin1Char('z') &&
               !token.contains(QLatin1Char('<'));
    });
    return written ? proseCostInWords(costText, cardName)
                   : CostWriter(cardName).parts(tokens).join(QStringLiteral(", "));
}

QString costPartInWords(const CostPart &part, const QString &cardName)
{
    return CostWriter(cardName).parts({part.raw}).join(QStringLiteral(", "));
}

QString costSelectorInWords(const QString &text, const QString &cardName)
{
    static const RE split(QStringLiteral("\\A((?:cards? to \\w+: |untapped )?)([\\s\\S]*)\\z"));
    static const RE selectorShape(QStringLiteral("\\A[A-Z][a-z]+(?:[.;][\\s\\S]+)?\\z"));
    static const RE otherSelector(QStringLiteral("[.+](?:Strictly)?Other\\b"));
    const QRegularExpressionMatch match = split.match(text);
    const QString lead = match.captured(1);
    const QString what = match.captured(2);
    const CostWriter writer(cardName);
    if (isSelf(what)) {
        return lead + writer.self();
    }
    // A selector is a type with nothing after it, or with qualifiers; a description is written with spaces.
    if (!matches(what, selectorShape)) {
        return lead + writer.named(what);
    }
    const QStringList alternatives = what.split(QLatin1Char(';'));
    const bool other = std::all_of(alternatives.cbegin(), alternatives.cend(),
                                   [](const QString &alternative) { return matches(alternative, otherSelector); });
    const QString words = writer.selector(what, false, lead.startsWith(QLatin1String("card")));
    return lead + (other ? QStringLiteral("another ") + words : words);
}

QString proseCostInWords(const QString &text, const QString &cardName)
{
    if (!text.contains(QLatin1Char('<'))) {
        return text;
    }
    // One or more script parts in a row inside a sentence, with a "Pay " before them that the words may not need.
    static const QString onePart = QStringLiteral("(?:[A-Z][a-z]+[A-Za-z]*|tapXType|untapYType)<[\\w-][^<>]*(?:>|\\z)");
    static const RE inText(QStringLiteral("(\\bPay | )?(\\b%1(?:\\s*%1)*)").arg(onePart));
    static const RE afterMana(QStringLiteral("(?:\\}|(?:\\A|[\\s(:])(?:\\d+|[WUBRGCSXTQP]{1,3}))\\z"));
    static const RE afterCycling(QStringLiteral("cycling\\z"), RE::CaseInsensitiveOption);
    static const RE atStart(QStringLiteral("(?:\\A|[:") + QChar(0x2014) + QStringLiteral("])\\z"));
    static const RE glued(QStringLiteral(">(?=\\S)"));
    const CostWriter writer(cardName);
    return replaceEach(text, inText, [&](const QRegularExpressionMatch &match) {
        const QString run = QString(match.captured(2)).replace(glued, QStringLiteral("> "));
        const QString words = writer.parts(costTokens(run)).join(QStringLiteral(", "));
        const QString lead = match.captured(1);
        const QString before = text.left(match.capturedStart());
        if (lead == QLatin1String("Pay ")) {
            return words;
        }
        // After mana the part is the next item of the same cost: "2 B, Discard a card".
        if (matches(before, afterMana)) {
            return QStringLiteral(", ") + words;
        }
        if (matches(before, afterCycling)) {
            return QChar(0x2014) + words;
        }
        const bool sentence = matches(before, atStart) || (lead.isEmpty() && before.endsWith(QLatin1Char('(')));
        return lead + (sentence ? words : lowerFirst(words));
    });
}

} // namespace rules
