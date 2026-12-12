#include "inner_deck_list_node.h"

#include "deck_list_card_node.h"
#include "libcockatrice/deck_list/tree/abstract_deck_list_card_node.h"
#include "libcockatrice/deck_list/tree/abstract_deck_list_node.h"

#include <QObject>
#include <QSharedPointer>
#include <QStringView>
#include <QXmlStreamAttributes>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <QtGlobal>
#include <algorithm>
#include <compare>

InnerDecklistNode::InnerDecklistNode(InnerDecklistNode *other, InnerDecklistNode *_parent)
    : AbstractDecklistNode(_parent), name(other->getName())
{
    for (int i = 0; i < other->size(); ++i) {
        auto *inner = dynamic_cast<InnerDecklistNode *>(other->at(i));
        if (inner) {
            new InnerDecklistNode(inner, this);
        } else {
            new DecklistCardNode(dynamic_cast<DecklistCardNode *>(other->at(i)), this);
        }
    }
}

InnerDecklistNode::~InnerDecklistNode()
{
    clearTree();
}

QString InnerDecklistNode::visibleNameFromName(const QString &_name)
{
    if (_name == DECK_ZONE_MAIN) {
        return QObject::tr("Maindeck");
    }
    if (_name == DECK_ZONE_SIDE) {
        return QObject::tr("Sideboard");
    } else if (_name == DECK_ZONE_TOKENS) {
        return QObject::tr("Tokens");
    } else if (_name == DECK_ZONE_MAYBEBOARD) {
        return QObject::tr("Maybeboard");
    } else {
        return _name;
    }
}

void InnerDecklistNode::setSortMethod(DeckSortMethod method)
{
    sortMethod = method;
    for (int i = 0; i < size(); i++) {
        at(i)->setSortMethod(method);
    }
}

const QList<QString> &InnerDecklistNode::boardZoneNames()
{
    static const QList<QString> names = {QString(DECK_ZONE_MAIN), QString(DECK_ZONE_SIDE),
                                         QString(DECK_ZONE_MAYBEBOARD)};
    return names;
}

QString InnerDecklistNode::getVisibleName() const
{
    return visibleNameFromName(name);
}

void InnerDecklistNode::clearTree()
{
    for (int i = 0; i < size(); i++) {
        delete at(i);
    }
    clear();
}

AbstractDecklistNode *InnerDecklistNode::findChild(const QString &_name)
{
    for (int i = 0; i < size(); i++) {
        if (at(i)->getName() == _name) {
            return at(i);
        }
    }
    return nullptr;
}

AbstractDecklistNode *InnerDecklistNode::findCardChildByNameProviderIdAndNumber(const QString &_name,
                                                                                const QString &_providerId,
                                                                                const QString &_cardNumber)
{
    for (const auto &i : *this) {
        if (!i || i->getName() != _name) {
            continue;
        }
        if (_cardNumber != "" && i->getCardCollectorNumber() != _cardNumber) {
            continue;
        }
        if (_providerId != "" && i->getCardProviderId() != _providerId) {
            continue;
        }
        return i;
    }
    return nullptr;
}

int InnerDecklistNode::height() const
{
    if (isEmpty()) {
        return 1;
    }
    return at(0)->height() + 1;
}

int InnerDecklistNode::recursiveCount(bool countTotalCards) const
{
    int result = 0;
    for (int i = 0; i < size(); i++) {
        auto *node = dynamic_cast<InnerDecklistNode *>(at(i));

        if (node) {
            result += node->recursiveCount(countTotalCards);
        } else if (countTotalCards) {
            result += dynamic_cast<AbstractDecklistCardNode *>(at(i))->getNumber();
        } else {
            result++;
        }
    }
    return result;
}

bool InnerDecklistNode::compare(AbstractDecklistNode *other) const
{
    switch (sortMethod) {
        case ByNumber:
            return compareNumber(other);
        case ByName:
            return compareName(other);
        default:
            return false;
    }
}

bool InnerDecklistNode::compareNumber(AbstractDecklistNode *other) const
{
    auto *other2 = dynamic_cast<InnerDecklistNode *>(other);
    if (other2) {
        int n1 = recursiveCount(true);
        int n2 = other2->recursiveCount(true);
        return (n1 != n2) ? (n1 > n2) : compareName(other);
    } else {
        return false;
    }
}

bool InnerDecklistNode::compareName(AbstractDecklistNode *other) const
{
    auto *other2 = dynamic_cast<InnerDecklistNode *>(other);
    if (other2) {
        return (getName() > other2->getName());
    } else {
        return false;
    }
}

/**
 * DECK-FOIL: the finish named by a card's `foil` attribute. A plain flag ("1", "true") is traditional foil; a finish
 * name is kept as lowercase letters only (at most 32), so a client can't send arbitrary text to every player.
 */
static QString foilFinishFromAttribute(const QString &raw)
{
    const QString value = raw.trimmed().toLower();
    if (value.isEmpty() || value == QLatin1String("0") || value == QLatin1String("false")) {
        return {};
    }
    if (value == QLatin1String("1") || value == QLatin1String("true")) {
        return QStringLiteral("traditional");
    }
    if (value.size() > 32) {
        return {};
    }
    for (const QChar c : value) {
        if (c < QLatin1Char('a') || c > QLatin1Char('z')) {
            return {};
        }
    }
    return value;
}

int InnerDecklistNode::readCardElement(QXmlStreamReader *xml, int remainingBudget, bool forceCommander)
{
    const int amount = qMin(xml->attributes().value("number").toString().toInt(), remainingBudget);
    PrintingRef printing{.setCode = xml->attributes().value("setShortName").toString(),
                         .collectorNumber = xml->attributes().value("collectorNumber").toString(),
                         .providerId = xml->attributes().value("uuid").toString()};
    auto *node = new DecklistCardNode(xml->attributes().value("name").toString(), amount, this, -1, printing);
    const QString commanderAttr = xml->attributes().value("commander").toString().trimmed().toLower();
    node->setCommander(forceCommander || commanderAttr == "1" || commanderAttr == "true");
    node->setFoil(foilFinishFromAttribute(xml->attributes().value("foil").toString()));
    return amount;
}

int InnerDecklistNode::readElement(QXmlStreamReader *xml, int limit, bool forceCommander)
{
    int totalCards = 0;
    while (!xml->atEnd()) {
        xml->readNext();
        const QString childName = xml->name().toString();
        const int remainingBudget = limit - totalCards;
        if (xml->isStartElement()) {
            if (childName == "zone") {
                auto *newZone = new InnerDecklistNode(xml->attributes().value("name").toString(), this);
                totalCards += newZone->readElement(xml, remainingBudget, forceCommander);
            } else if (childName == "card") {
                totalCards += readCardElement(xml, remainingBudget, forceCommander);
            }
        } else if (xml->isEndElement() && (childName == "zone")) {
            return totalCards;
        }
    }
    return totalCards;
}

void InnerDecklistNode::writeElement(QXmlStreamWriter *xml)
{
    xml->writeStartElement("zone");
    xml->writeAttribute("name", name);
    for (int i = 0; i < size(); i++) {
        at(i)->writeElement(xml);
    }
    xml->writeEndElement(); // zone
}

QList<QPair<int, AbstractDecklistNode *>> InnerDecklistNode::indexedSnapshot() const
{
    QList<QPair<int, AbstractDecklistNode *>> snapshot(size());
    for (int i = size() - 1; i >= 0; --i) {
        snapshot[i].first = i;
        snapshot[i].second = at(i);
    }
    return snapshot;
}

QList<QPair<int, int>> InnerDecklistNode::applySortedOrder(const QList<QPair<int, AbstractDecklistNode *>> &sorted)
{
    QList<QPair<int, int>> result(size());
    for (int i = size() - 1; i >= 0; --i) {
        result[i].first = sorted[i].first;
        result[i].second = i;
        replace(i, sorted[i].second);
    }
    return result;
}

QList<QPair<int, int>> InnerDecklistNode::sort(Qt::SortOrder order)
{
    auto snapshot = indexedSnapshot();

    auto cmp = [order](const auto &a, const auto &b) {
        return (order == Qt::AscendingOrder) ? (b.second->compare(a.second)) : (a.second->compare(b.second));
    };
    std::sort(snapshot.begin(), snapshot.end(), cmp);

    return applySortedOrder(snapshot);
}
