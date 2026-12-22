#include <functional>
#include <memory>

#include <QCoreApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QSemaphore>
#include <QThread>

#include "application/systemproxysession.h"

namespace
{
class FakeSystemProxyBackend : public SystemProxyBackend
{
public:
    bool conflict = false;
    int conflictChecks = 0;
    int applyCalls = 0;
    int clearCalls = 0;
    ProxyChangeResult applyResult = ProxyChangeResult::Success;
    ProxyChangeResult clearResult = ProxyChangeResult::Success;
    SystemProxyConfig lastConfig;
    QSemaphore operationStarted;
    QSemaphore allowOperationToFinish;

    std::optional<bool> hasConflict(const SystemProxyConfig &config) override
    {
        ++conflictChecks;
        lastConfig = config;
        return conflict;
    }

    ProxyChangeResult apply(const SystemProxyConfig &config) override
    {
        ++applyCalls;
        lastConfig = config;
        operationStarted.release();
        allowOperationToFinish.acquire();
        return applyResult;
    }

    ProxyChangeResult clear() override
    {
        ++clearCalls;
        return clearResult;
    }
};

bool waitUntil(const std::function<bool()> &condition)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < 1000)
    {
        QCoreApplication::processEvents();
        QThread::msleep(1);
    }
    return condition();
}

bool cleansUpLateAndPartialWritesWithoutRetryLoops()
{
    auto backend = std::make_unique<FakeSystemProxyBackend>();
    auto *fake = backend.get();
    SystemProxySession session(std::move(backend));
    fake->applyResult = ProxyChangeResult::Partial;
    fake->clearResult = ProxyChangeResult::Failed;
    QList<bool> busyChanges;
    QObject::connect(&session, &SystemProxySession::busyChanged, [&](bool busy) { busyChanges << busy; });
    int failedClears = 0;
    QObject::connect(&session, &SystemProxySession::operationFinished,
                     [&](SystemProxySession::Operation operation, ProxyChangeResult result)
    {
        if (operation == SystemProxySession::Operation::Disable && result == ProxyChangeResult::Failed)
            ++failedClears;
    });
    if (!session.enable({})) return false;
    session.clearAfterDisconnect();
    fake->allowOperationToFinish.release();
    if (!waitUntil([&]() { return !session.isBusy(); }) || session.isEnabled()
        || !session.requiresCleanup() || fake->clearCalls != 1 || failedClears != 1
        || busyChanges != QList<bool>{true, false}) return false;

    fake->clearResult = ProxyChangeResult::Success;
    if (!session.disable() || !waitUntil([&]() { return !session.isBusy(); })
        || session.requiresCleanup() || fake->clearCalls != 2) return false;

    // A failed apply made no changes. Never clear someone else's proxy on exit.
    fake->applyResult = ProxyChangeResult::Failed;
    if (!session.enable({})) return false;
    fake->allowOperationToFinish.release();
    session.clearBeforeShutdown();
    return fake->clearCalls == 2;
}

bool delegatesPlatformOperationsAsynchronouslyAndTracksOwnedState()
{
    auto backend = std::make_unique<FakeSystemProxyBackend>();
    FakeSystemProxyBackend *fake = backend.get();
    fake->conflict = true;
    SystemProxySession session(std::move(backend));
    const SystemProxyConfig config{1081, 1080, "localhost"};

    bool conflictResult = false;
    QObject::connect(&session, &SystemProxySession::conflictCheckFinished,
                     [&](std::optional<bool> conflict) { conflictResult = conflict.value_or(false); });
    if (!session.checkConflict(config)
        || !waitUntil([&]() { return !session.isBusy(); })
        || !conflictResult
        || fake->conflictChecks != 1
        || session.isEnabled())
    {
        qCritical() << "delegatesPlatformOperationsAsynchronouslyAndTracksOwnedState failed at conflict check";
        return false;
    }

    if (!session.enable(config)
        || !fake->operationStarted.tryAcquire(1, 1000)
        || !session.isBusy()
        || session.isEnabled()
        || session.disable())
    {
        qCritical() << "delegatesPlatformOperationsAsynchronouslyAndTracksOwnedState failed while enabling";
        return false;
    }

    fake->allowOperationToFinish.release();
    if (!waitUntil([&]() { return !session.isBusy(); })
        || !session.isEnabled()
        || fake->applyCalls != 1
        || fake->lastConfig.httpPort != 1081
        || fake->lastConfig.socksPort != 1080
        || fake->lastConfig.bypass != "localhost")
    {
        qCritical() << "delegatesPlatformOperationsAsynchronouslyAndTracksOwnedState failed after enabling";
        return false;
    }

    if (!session.disable()
        || !waitUntil([&]() { return !session.isBusy(); })
        || session.isEnabled()
        || fake->clearCalls != 1)
    {
        qCritical() << "delegatesPlatformOperationsAsynchronouslyAndTracksOwnedState failed at disable";
        return false;
    }

    if (!session.disable()
        || !waitUntil([&]() { return !session.isBusy(); })
        || fake->clearCalls != 2)
    {
        qCritical() << "disable must also support clearing externally-owned proxy state";
        return false;
    }

    fake->applyResult = ProxyChangeResult::Failed;
    if (!session.enable(config)
        || !fake->operationStarted.tryAcquire(1, 1000))
    {
        qCritical() << "failed enable did not start";
        return false;
    }
    fake->allowOperationToFinish.release();
    if (!waitUntil([&]() { return !session.isBusy(); }) || session.isEnabled())
    {
        qCritical() << "failed enable must not change owned state";
        return false;
    }
    fake->applyResult = ProxyChangeResult::Success;

    if (!session.enable(config)
        || !fake->operationStarted.tryAcquire(1, 1000))
    {
        qCritical() << "clearBeforeShutdown failed to start enable";
        return false;
    }
    fake->allowOperationToFinish.release();
    session.clearBeforeShutdown();
    if (session.isBusy()
        || session.isEnabled()
        || fake->applyCalls != 3
        || fake->clearCalls != 3)
    {
        qCritical() << "clearBeforeShutdown must clear an in-flight enable";
        return false;
    }
    return true;
}
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    return delegatesPlatformOperationsAsynchronouslyAndTracksOwnedState()
        && cleansUpLateAndPartialWritesWithoutRetryLoops() ? 0 : 1;
}
