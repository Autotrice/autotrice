// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "server_cast_preview.h"

#include "server_card.h"
#include "server_eval_cache.h"

CastPreviewOverlay::CastPreviewOverlay(Server_Game *game, Server_Card *card) : game(game), card(card)
{
}

CastPreviewOverlay::~CastPreviewOverlay()
{
    if (!card) {
        return;
    }
    bool changed = false;
    if (bestowedHeld && card->isBestowed() != wasBestowed) {
        card->setBestowed(wasBestowed);
        changed = true;
    }
    if (prototypedHeld && card->isPrototyped() != wasPrototyped) {
        card->setPrototyped(wasPrototyped);
        changed = true;
    }
    if (castInfoHeld) {
        card->setCastInfo(savedZone, savedTax);
        changed = true;
    }
    if (faceHeld) {
        card->setActiveFace(savedFace);
        changed = true;
    }
    if (changed) {
        invalidate();
    }
}

void CastPreviewOverlay::watchMarks()
{
    if (!card) {
        return;
    }
    wasBestowed = card->isBestowed();
    wasPrototyped = card->isPrototyped();
    bestowedHeld = true;
    prototypedHeld = true;
}

void CastPreviewOverlay::previewCastInfo(const QString &fromZone, int taxOwed)
{
    if (!card) {
        return;
    }
    if (!castInfoHeld) {
        savedZone = card->getCastFromZone();
        savedTax = card->getCastTaxOwed();
        castInfoHeld = true;
    }
    card->setCastInfo(fromZone, taxOwed);
    invalidate();
}

void CastPreviewOverlay::previewFace(const QString &face)
{
    if (!card) {
        return;
    }
    if (!faceHeld) {
        savedFace = card->getActiveFace();
        faceHeld = true;
    }
    card->setActiveFace(face);
    invalidate(); // the printed face is cached per card
}

void CastPreviewOverlay::keepBestowed()
{
    bestowedHeld = false;
}

void CastPreviewOverlay::keepPrototyped()
{
    prototypedHeld = false;
}

void CastPreviewOverlay::keepFace()
{
    faceHeld = false;
}

QString CastPreviewOverlay::faceBeforePreview() const
{
    if (faceHeld) {
        return savedFace;
    }
    return card ? card->getActiveFace() : QString();
}

void CastPreviewOverlay::invalidate() const
{
    serverrules::invalidateActiveEvalCache(game);
}
