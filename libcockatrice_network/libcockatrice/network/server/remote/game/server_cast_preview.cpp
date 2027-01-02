// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "server_cast_preview.h"

#include "server_card.h"
#include "server_cardzone.h"

#include <libcockatrice/utility/zone_names.h>

namespace
{
thread_local CastPreviewOverlay *t_activePreview = nullptr;
} // namespace

CastPreviewOverlay::CastPreviewOverlay(const Server_Card *card, State initial)
    : card(card), prev(t_activePreview), overrides(std::move(initial))
{
    t_activePreview = this;
}

CastPreviewOverlay::~CastPreviewOverlay()
{
    if (t_activePreview == this) {
        t_activePreview = prev;
        return;
    }
    for (CastPreviewOverlay **slot = &t_activePreview; *slot; slot = &(*slot)->prev) {
        if (*slot == this) {
            *slot = prev;
            break;
        }
    }
}

void CastPreviewOverlay::previewCastInfo(const QString &fromZone, int taxOwed)
{
    if (!card) {
        return;
    }
    overrides.castFromZone = fromZone;
    overrides.castTaxOwed = taxOwed;
}

void CastPreviewOverlay::previewFace(const QString &face)
{
    if (!card) {
        return;
    }
    overrides.activeFace = face;
}

void CastPreviewOverlay::previewBestowed()
{
    if (!card) {
        return;
    }
    overrides.castMode = CastMode::Bestow;
}

void CastPreviewOverlay::previewPrototyped()
{
    if (!card) {
        return;
    }
    overrides.castMode = CastMode::Prototype;
}

bool CastPreviewOverlay::isOverlaid(const Server_Card *card)
{
    if (!card || !t_activePreview) {
        return false;
    }
    for (const CastPreviewOverlay *cur = t_activePreview; cur; cur = cur->prev) {
        if (cur->card == card && cur->overrides.hasOverride()) {
            return true;
        }
    }
    return false;
}

bool CastPreviewOverlay::anyTableCardOverlaid()
{
    if (!t_activePreview) {
        return false;
    }
    for (const CastPreviewOverlay *cur = t_activePreview; cur; cur = cur->prev) {
        if (cur->card && cur->overrides.hasOverride()) {
            const Server_CardZone *zone = cur->card->getZone();
            if (zone && zone->getName() == QLatin1String(ZoneNames::TABLE)) {
                return true;
            }
        }
    }
    return false;
}

QString CastPreviewOverlay::castFromZoneOf(const Server_Card *card)
{
    if (!card) {
        return {};
    }
    for (const CastPreviewOverlay *cur = t_activePreview; cur; cur = cur->prev) {
        if (cur->card == card && cur->overrides.castFromZone) {
            return *cur->overrides.castFromZone;
        }
    }
    return card->getCastFromZone();
}

int CastPreviewOverlay::castTaxOwedOf(const Server_Card *card)
{
    if (!card) {
        return 0;
    }
    for (const CastPreviewOverlay *cur = t_activePreview; cur; cur = cur->prev) {
        if (cur->card == card && cur->overrides.castTaxOwed) {
            return *cur->overrides.castTaxOwed;
        }
    }
    return card->getCastTaxOwed();
}

QString CastPreviewOverlay::activeFaceOf(const Server_Card *card)
{
    if (!card) {
        return {};
    }
    for (const CastPreviewOverlay *cur = t_activePreview; cur; cur = cur->prev) {
        if (cur->card == card && cur->overrides.activeFace) {
            return *cur->overrides.activeFace;
        }
    }
    return card->getActiveFace();
}

CastMode CastPreviewOverlay::castModeOf(const Server_Card *card)
{
    if (!card) {
        return CastMode::Normal;
    }
    for (const CastPreviewOverlay *cur = t_activePreview; cur; cur = cur->prev) {
        if (cur->card == card && cur->overrides.castMode) {
            return *cur->overrides.castMode;
        }
    }
    return card->castAs().mode;
}

QString CastPreviewOverlay::faceBeforePreview() const
{
    if (!card) {
        return {};
    }
    for (const CastPreviewOverlay *cur = prev; cur; cur = cur->prev) {
        if (cur->card == card && cur->overrides.activeFace) {
            return *cur->overrides.activeFace;
        }
    }
    return card->getActiveFace();
}
