// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef SERVER_CAST_PREVIEW_H
#define SERVER_CAST_PREVIEW_H

#include <QString>

class Server_Card;
class Server_Game;

/**
 * The marks a spell carries while its cast is still being priced or checked (#4657 D.4): cast zone and commander tax,
 * active face, bestowed and prototyped (CR 601.2b). Leaving the scope puts back what was not kept and drops the open
 * evaluation cache, which would otherwise still hold the previewed facts (#4651).
 */
class CastPreviewOverlay
{
public:
    CastPreviewOverlay(Server_Game *game, Server_Card *card);
    ~CastPreviewOverlay();
    CastPreviewOverlay(const CastPreviewOverlay &) = delete;
    CastPreviewOverlay &operator=(const CastPreviewOverlay &) = delete;

    /** Restores the bestowed and prototyped marks on exit, however they were set, unless kept. */
    void watchMarks();
    void previewCastInfo(const QString &fromZone, int taxOwed);
    void previewFace(const QString &face);

    void keepBestowed();
    void keepPrototyped();
    void keepFace();

    /** The face the spell had before previewFace(), or the current one if no face is being previewed. */
    QString faceBeforePreview() const;

private:
    void invalidate() const;

    Server_Game *game;
    Server_Card *card;
    bool wasBestowed = false;
    bool wasPrototyped = false;
    bool bestowedHeld = false;
    bool prototypedHeld = false;
    bool castInfoHeld = false;
    bool faceHeld = false;
    QString savedZone;
    int savedTax = 0;
    QString savedFace;
};

#endif // SERVER_CAST_PREVIEW_H
