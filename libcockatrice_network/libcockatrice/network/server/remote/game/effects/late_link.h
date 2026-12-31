#ifndef SERVER_LATE_LINK_H
#define SERVER_LATE_LINK_H

// review-G6-L3: the links of a planned chain that the plan expands late, when it reaches them, kept beside the chain
// instead of as marker params on the links. The link itself stays in the chain as written; the record says why it
// waits. Every place that moves the chain's indexes (a splice, an insert, a pause) moves the records with them.

#include <QList>
#include <algorithm>

namespace resolvesegment
{

struct LateLink
{
    enum class Why
    {
        UnlessReadsPick, ///< t8-796a: its UnlessCost$ reads a number an earlier link picks (or an earlier card's cost)
        UnlessPerPass,   ///< t8-796c: the same, on a RepeatEach pass body the chain walk judged (a store may carry it)
        VoteAfterQuestion,  ///< t8-995b: a vote that waits for an earlier link's question (CR 608.2c)
        RepeatPass,         ///< t8-818a: a Repeat marker whose later passes are expanded, not spliced raw
        ClashAfterHandMove, ///< #4403: a clash that waits for an earlier link that moves cards out of a hand
        RepeatGateReadsPick ///< #4241: a Repeat whose ConditionCheckSVar$ reads the number an earlier ChooseNumber
                            ///< picks
    };
    Why why = Why::UnlessReadsPick;
    int chainIndex = -1;
};

/// The record of the link at @p index, or nullptr when it is planned as written.
inline const LateLink *lateLinkAt(const QList<LateLink> &records, int index)
{
    for (const LateLink &record : records) {
        if (record.chainIndex == index) {
            return &record;
        }
    }
    return nullptr;
}

inline bool isLateUnless(const LateLink *record)
{
    return record && (record->why == LateLink::Why::UnlessReadsPick || record->why == LateLink::Why::UnlessPerPass);
}

inline bool lateLinkIs(const QList<LateLink> &records, int index, LateLink::Why why)
{
    const LateLink *record = lateLinkAt(records, index);
    return record && record->why == why;
}

/// Records @p why for the link at @p index (one record per link: a later one replaces it).
inline void setLateLink(QList<LateLink> &records, int index, LateLink::Why why)
{
    records.removeIf([index](const LateLink &record) { return record.chainIndex == index; });
    records.append({why, index});
}

/// The link at @p index was replaced by one planned as written.
inline void dropLateLinkAt(QList<LateLink> &records, int index)
{
    records.removeIf([index](const LateLink &record) { return record.chainIndex == index; });
}

/// The link at @p marker was replaced by @p shift + 1 links: its record goes, and the later links move by @p shift.
inline void spliceLateLinks(QList<LateLink> &records, int marker, int shift)
{
    dropLateLinkAt(records, marker);
    for (LateLink &record : records) {
        if (record.chainIndex > marker) {
            record.chainIndex += shift;
        }
    }
}

/// A link was inserted at @p at: the links from there on move one down.
inline void insertLateLinkGap(QList<LateLink> &records, int at)
{
    for (LateLink &record : records) {
        if (record.chainIndex >= at) {
            ++record.chainIndex;
        }
    }
}

/// The records of a chain spliced in at @p offset.
inline void addLateLinks(QList<LateLink> &records, const QList<LateLink> &inner, int offset)
{
    for (const LateLink &record : inner) {
        setLateLink(records, record.chainIndex + offset, record.why);
    }
}

} // namespace resolvesegment

#endif
