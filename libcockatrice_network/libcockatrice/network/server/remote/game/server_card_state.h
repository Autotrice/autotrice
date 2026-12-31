#ifndef SERVER_CARD_STATE_H
#define SERVER_CARD_STATE_H

#include "server_card.h"

/// Aliases so the field list below has no commas inside a type (it is a macro argument).
using CardCounterMap = QMap<int, int>;
using CardCounterTypeMap = QMap<int, QString>;
using CardIdByPlayer = QMap<int, int>;
using CardPtrList = QList<Server_Card *>;
using ArrowTargetPtr = QPointer<Server_ArrowTarget>;

/// Every data member of Server_Card, once: (type, name). Server_CardState, captureAll(), restoreAll() and the state
/// comparison are all generated from this list, so a field added to Server_Card is covered by adding ONE line here.
/// Keep it in step with the private section of Server_Card (the undo-redesign doc, 4.2 and 4.7).
// clang-format off
#define SERVER_CARD_STATE_FIELDS(X)                                                                                    \
    X(Server_CardZone *, zone)                                                                                         \
    X(int, lastTablePlayerId)                                                                                          \
    X(int, ownerPlayerId)                                                                                              \
    X(bool, hostLeftBattlefield)                                                                                       \
    X(int, id)                                                                                                         \
    X(CardIdByPlayer, previousCardIds)                                                                                  \
    X(int, coord_x)                                                                                                    \
    X(int, coord_y)                                                                                                    \
    X(int, freeX)                                                                                                      \
    X(int, freeY)                                                                                                      \
    X(CardRef, cardRef)                                                                                                \
    X(QString, foil)                                                                                                   \
    X(CardCounterMap, counters)                                                                                        \
    X(CardCounterTypeMap, counterTypes)                                                                                \
    X(QStringList, stickers)                                                                                           \
    X(bool, tapped)                                                                                                    \
    X(bool, attacking)                                                                                                 \
    X(bool, facedown)                                                                                                  \
    X(QString, color)                                                                                                  \
    X(QString, ptString)                                                                                               \
    X(QString, basePT)                                                                                                 \
    X(bool, ptOverride)                                                                                                \
    X(int, manualPowerDelta)                                                                                           \
    X(int, manualToughnessDelta)                                                                                       \
    X(QString, annotation)                                                                                             \
    X(bool, destroyOnZoneChange)                                                                                       \
    X(QString, tokenScript)                                                                                            \
    X(QString, tokenTypes)                                                                                             \
    X(QStringList, manualTypes)                                                                                        \
    X(bool, doesntUntap)                                                                                               \
    X(bool, commander)                                                                                                 \
    X(Server_Card *, parentCard)                                                                                       \
    X(CardPtrList, attachedCards)                                                                                      \
    X(int, enchantedPlayerId)                                                                                          \
    X(int, enchantedGraveCardId)                                                                                       \
    X(int, enchantedGraveOwnerId)                                                                                      \
    X(int, enchantedGraveZoneChanges)                                                                                  \
    X(quintptr, enchantedGraveHostObject)                                                                              \
    X(Server_Card *, stashedCard)                                                                                      \
    X(CardPtrList, mergedCards)                                                                                        \
    X(int, mergedTop)                                                                                                  \
    X(Server_Card::DepartedMerge, departedMerge)                                                                       \
    X(int, offeredTrigger)                                                                                             \
    X(QString, offeredTriggerSvar)                                                                                     \
    X(ArrowTargetPtr, offeredTriggerSource)                                                                            \
    X(TriggerEventRecord, offeredEvent)                                                                                \
    X(TriggerEventRecord, spawnerEvent)                                                                                \
    X(bool, spawnerEventSet)                                                                                           \
    X(QList<OfferedMember>, offeredQueue)                                                                              \
    X(int, offeredOriginId)                                                                                            \
    X(int, offeredChosenPlayerId)                                                                                      \
    X(int, offeredAbility)                                                                                             \
    X(int, riderActivationIndex)                                                                                       \
    X(QStringList, offeredActivationKinds)                                                                             \
    X(bool, offeredCantCopy)                                                                                           \
    X(ArrowTargetPtr, originalHost)                                                                                    \
    X(CardRulesState, rules)
// clang-format on

/// A value copy of one Server_Card, in place of the card (same object, same pointers) not instead of it.
struct Server_CardState
{
#define SERVER_CARD_STATE_MEMBER(type, name) type name{};
    SERVER_CARD_STATE_FIELDS(SERVER_CARD_STATE_MEMBER)
#undef SERVER_CARD_STATE_MEMBER
};

#endif
