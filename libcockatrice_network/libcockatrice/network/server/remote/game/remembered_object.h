#ifndef REMEMBERED_OBJECT_H
#define REMEMBERED_OBJECT_H

#include <QObject>
#include <QPointer>
#include <QString>

class Server_Card;
class Server_Player;

/// FX-S4: a card an Effect remembers. Held as the card's identity (object and id) and the zone it was in when the
/// Effect resolved, never dereferenced unless it is found there: the card has moved when no live player's zone of
/// that name holds this object any more.
struct RememberedObject
{
    const Server_Card *card = nullptr;
    int cardId = -1;
    QString zone;         ///< ZoneNames of the zone it is watched in
    int zoneChanges = -1; ///< DELAYED-TRIGGER: the card's zone-change count when remembered (-1: not recorded)
    /// S5-1: the same card, set by recordObjects. Null once the card is deleted, so that another card
    /// made at its address is not taken for it. @ref recorded: whether it was set at all.
    QPointer<QObject> object = {};
    bool recorded = false;
    /// Never-reused serial of the remembered card (0: not recorded), so a token made again by undo is still the same.
    quintptr serial = 0;
};

/// F3-1: the card, if it is still the object that was recorded: not deleted, and no zone change since (CR 400.7).
/// Null for a record that was never taken (recorded == false).
Server_Card *sameObject(const RememberedObject &object);

/// F3-1: a record of @p card as it is now: id, zone, zone-change count and a pointer that goes null when it is deleted.
RememberedObject recordObject(Server_Card *card);

/// The player whose battlefield the recorded permanent is on now: a control change keeps the object but gives it
/// another player and card id, so a planned step asks this when it runs. Null when it is not on a battlefield or is not
/// the recorded object any more (CR 400.7).
Server_Player *battlefieldHolder(const RememberedObject &object);

/// Points @p controller, whose battlefield a step was planned for, at the one the recorded @p subject is on now. False
/// when it left the battlefield, even if it came back (CR 400.7): the step does nothing. A subject that was not
/// recorded keeps the planned controller.
bool followSubject(const RememberedObject &subject, Server_Player *&controller);

#endif
