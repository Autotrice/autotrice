#ifndef SIGNALHANDLER_H
#define SIGNALHANDLER_H

#include <QObject>
#include <qtmetamacros.h>

class QSocketNotifier;

class SignalHandler : public QObject
{
    Q_OBJECT
public:
    SignalHandler(QObject *parent = 0);
    ~SignalHandler() override;
    static void sigHupHandler(int /* sig */);
    static void sigTermHandler(int /* sig */);
    static void sigSegvHandler(int sig);

signals:
    void sigShutdownRequested();

private:
    static int sigHupFD[2];
    static int sigTermFD[2];
    QSocketNotifier *snHup;
    QSocketNotifier *snTerm = nullptr;
    bool shutdownEmitted = false;
private slots:
    void internalSigHupHandler();
    void internalSigTermHandler();
};

#endif
