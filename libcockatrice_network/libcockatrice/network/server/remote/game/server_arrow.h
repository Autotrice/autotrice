#ifndef SERVER_ARROW_H
#define SERVER_ARROW_H

#include <QtGlobal>
#include <libcockatrice/protocol/pb/color.pb.h>

class Server_Card;
class Server_ArrowTarget;
class ServerInfo_Arrow;

class Server_Arrow
{
private:
    int id;
    Server_Card *startCard;
    Server_ArrowTarget *targetItem;
    color arrowColor;
    int phaseCreated, phaseDeleted;

public:
    /// FIZZLE-SINGLE-TARGET: whether the target was a legal one for the spell when the arrow was drawn. Server-side
    /// only (never sent to clients). Unknown when the server could not tell; resolution then refuses an illegal target
    /// instead of fizzling.
    enum class DrawnLegality
    {
        Unknown,
        Legal,
        Illegal
    };

private:
    DrawnLegality drawnLegality = DrawnLegality::Unknown;
    /// Bit i: the target was a legal one for the i-th targeted link of the spell/ability when the arrow was drawn.
    quint64 drawnLegalLinks = 0;

public:

    Server_Arrow(int _id,
                 Server_Card *_startCard,
                 Server_ArrowTarget *_targetItem,
                 const color &_arrowColor,
                 int _phaseCreated,
                 int _phaseDeleted);
    int getId() const
    {
        return id;
    }
    void setId(int _id)
    {
        id = _id;
    }
    Server_Card *getStartCard() const
    {
        return startCard;
    }
    void setStartCard(Server_Card *startCard_)
    {
        startCard = startCard_;
    }
    Server_ArrowTarget *getTargetItem() const
    {
        return targetItem;
    }
    void setTargetItem(Server_ArrowTarget *targetItem_)
    {
        targetItem = targetItem_;
    }
    const color &getColor() const
    {
        return arrowColor;
    }
    int getPhaseCreated() const
    {
        return phaseCreated;
    }
    int getPhaseDeleted() const
    {
        return phaseDeleted;
    }
    bool checkPhaseDeletion(int phase) const // returns true if the arrow should be deleted in this phase
    {
        return phase < phaseCreated || phase >= phaseDeleted;
    }

    DrawnLegality getDrawnLegality() const
    {
        return drawnLegality;
    }
    void setDrawnLegality(DrawnLegality legality)
    {
        drawnLegality = legality;
    }
    quint64 getDrawnLegalLinks() const
    {
        return drawnLegalLinks;
    }
    void setDrawnLegalLinks(quint64 links)
    {
        drawnLegalLinks = links;
    }
    /// Whether the target was legal when drawn for the targeted link at @p ordinal in the spell/ability's chain.
    bool wasDrawnLegalForLink(int ordinal) const
    {
        return ordinal >= 0 && ordinal < 64 && (drawnLegalLinks & (quint64{1} << ordinal)) != 0;
    }
    /// Whether the stack object remembers this target once it leaves (Server_Card::getVanishedTargets): a target that
    /// was legal when drawn, or any target of an ability or trigger, whose legality isn't read as the arrow is drawn.
    bool countsWhenTargetLeaves() const;

    void getInfo(ServerInfo_Arrow *info);
};

#endif
