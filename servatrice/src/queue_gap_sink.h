#ifndef QUEUE_GAP_SINK_H
#define QUEUE_GAP_SINK_H

#include "submission_queue.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <game/server_gap_recorder.h>
#include <memory>

namespace gaplog
{

/**
 * Gap log sink that puts each finished game's gap report in the submission queue as a `gap_report` item, so the
 * maintainer can pull it with the admin tools without access to the server host. The payload is the same JSON the
 * file sink writes. Optionally also writes the local file (when @p alsoFileDir is set); the queue is the main route.
 */
class QueueGapSink : public GapSink
{
public:
    QueueGapSink(SubmissionQueue *queueIn, const QString &alsoFileDir = QString()) : queue(queueIn)
    {
        if (!alsoFileDir.isEmpty()) {
            file = std::make_unique<FileGapSink>(alsoFileDir);
        }
    }

    void submit(const GapReport &report) override
    {
        if (report.gaps.isEmpty()) {
            return;
        }
        if (queue) {
            const QJsonObject payload = QJsonDocument::fromJson(FileGapSink::toJson(report)).object();
            queue->enqueueGap(payload);
        }
        if (file) {
            file->submit(report);
        }
    }

private:
    SubmissionQueue *queue;
    std::unique_ptr<FileGapSink> file;
};

} // namespace gaplog

#endif
