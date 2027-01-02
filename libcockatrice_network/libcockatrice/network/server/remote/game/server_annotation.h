#ifndef SERVER_ANNOTATION_H
#define SERVER_ANNOTATION_H

#include <QString>

class Event_SetCardAttr;
class Server_Card;
class Server_Game;

/// The player an "Owner: name" line of @p annotation names, or nothing.
QString ownerNameIn(const QString &annotation);
/// @p annotation without any "Owner: name" line, keeping the other lines.
QString annotationWithoutOwner(const QString &annotation);
/// web#856: the id of the player @p annotation names as owner; -1 when it names none.
int annotationOwnerId(const Server_Game *game, const QString &annotation);
/// web#856: @p annotation as a client shows it: no "Owner:" line, and no " xN" count on a grouped trigger.
QString annotationDisplayText(const Server_Card &card, const QString &annotation);
/// web#856: the typed fields that go with an AttrAnnotation Event_SetCardAttr for @p card.
void setAnnotationFields(Event_SetCardAttr &event,
                         const Server_Game *game,
                         const Server_Card &card,
                         const QString &annotation);

#endif
