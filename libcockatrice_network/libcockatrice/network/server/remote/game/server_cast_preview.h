// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef SERVER_CAST_PREVIEW_H
#define SERVER_CAST_PREVIEW_H

#include "server_cast_choice.h"

#include <QString>
#include <optional>

class Server_Card;

/**
 * Read-only overlay for the cast metadata a spell exposes while its cast is being priced or checked (CR 601.2b):
 * cast zone and commander tax, active face, and bestowed / prototyped cast mode. Entering a scope pushes a
 * read-only view over a `const Server_Card` without mutating the live card or invalidating `BoardEvalCache`.
 */
class CastPreviewOverlay
{
public:
    /** Copyable value holding the previewed overrides for a single card. */
    struct State
    {
        std::optional<QString> castFromZone;
        std::optional<int> castTaxOwed;
        std::optional<QString> activeFace;
        std::optional<CastMode> castMode;

        bool hasOverride() const
        {
            return castFromZone.has_value() || castTaxOwed.has_value() || activeFace.has_value() ||
                   castMode.has_value();
        }
    };

    explicit CastPreviewOverlay(const Server_Card *card, State initial = {});
    ~CastPreviewOverlay();
    CastPreviewOverlay(const CastPreviewOverlay &) = delete;
    CastPreviewOverlay &operator=(const CastPreviewOverlay &) = delete;
    CastPreviewOverlay(CastPreviewOverlay &&) = delete;
    CastPreviewOverlay &operator=(CastPreviewOverlay &&) = delete;

    void previewCastInfo(const QString &fromZone, int taxOwed);
    void previewFace(const QString &face);
    void previewBestowed();
    void previewPrototyped();

    /** True when at least one non-empty preview overlay is currently active on @p card. */
    static bool isOverlaid(const Server_Card *card);
    /** True when at least one non-empty preview overlay is active on a card currently on a battlefield zone. */
    static bool anyTableCardOverlaid();

    /** Read-only accessors that consult active overlays (innermost first) before falling back to @p card. */
    static QString castFromZoneOf(const Server_Card *card);
    static int castTaxOwedOf(const Server_Card *card);
    static QString activeFaceOf(const Server_Card *card);
    static CastMode castModeOf(const Server_Card *card);

    /** The face @p card exposed before this overlay (from an outer overlay or the live card). */
    QString faceBeforePreview() const;
    const State &state() const
    {
        return overrides;
    }
    const Server_Card *target() const
    {
        return card;
    }
    bool hasActiveOverride() const
    {
        return overrides.hasOverride();
    }

private:
    const Server_Card *card = nullptr;
    CastPreviewOverlay *prev = nullptr;
    State overrides;
};

#endif // SERVER_CAST_PREVIEW_H
