#ifndef RNG_ABSTRACT_H
#define RNG_ABSTRACT_H

#include <QList>
#include <QObject>
#include <QtGlobal>
#include <qtmetamacros.h>

class RNG_Abstract : public QObject
{
    Q_OBJECT
public:
    explicit RNG_Abstract(QObject *parent = nullptr) : QObject(parent)
    {
    }
    virtual unsigned int rand(int min, int max) = 0;
    QList<int> makeNumbersVector(int n, int min, int max);
    [[nodiscard]] double testRandom(const QList<int> &numbers) const;
};

extern RNG_Abstract *rng;

namespace randompick
{
/// A uniform index into a list of @p size (> 0): one rng->rand(0, size - 1). CR 706: a random choice.
inline int index(int size)
{
    Q_ASSERT(size > 0);
    return static_cast<int>(rng->rand(0, size - 1));
}

/// Removes and returns a uniformly random element of @p items (non-empty): one index() draw.
template <typename List> auto takeOne(List &items)
{
    return items.takeAt(index(static_cast<int>(items.size())));
}

/// Fisher-Yates on the server RNG, stopped after @p count steps: afterwards the first @p count entries of @p items
/// are a uniform random selection, in random order, of the whole list. Step i swaps entry i with one drawn from
/// rand(i, size - 1); a full shuffle needs size - 1 steps. @p count above size is clamped.
template <typename List> void partialShuffle(List &items, int count)
{
    const int size = static_cast<int>(items.size());
    for (int i = 0; i < count && i < size; ++i) {
        items.swapItemsAt(i, static_cast<int>(rng->rand(i, size - 1)));
    }
}

/// CR 701.20: Fisher-Yates on items[first..last] (inclusive), the one shuffle loop. Backward: for i from last down to
/// first + 1, swap entries i and first + draw(i - first + 1), where draw(bound) is a uniform integer in [0, bound)
/// from the caller's own RNG (the server RNG, a swiss pairing RNG, a seeded generator). Fewer than two entries in the
/// range draw nothing. The caller checks that first and last lie inside @p items.
template <typename List, typename Draw> void shuffleRange(List &items, int first, int last, Draw &&draw)
{
    for (int i = last; i > first; --i) {
        items.swapItemsAt(i, first + static_cast<int>(draw(i - first + 1)));
    }
}

/// CR 701.20: a uniformly random order of @p items on the server RNG (size - 1 draws).
template <typename List> void shuffle(List &items)
{
    shuffleRange(items, 0, static_cast<int>(items.size()) - 1,
                 [](int bound) { return static_cast<int>(rng->rand(0, bound - 1)); });
}
} // namespace randompick

#endif
