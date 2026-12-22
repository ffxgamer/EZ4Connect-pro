#include "systemproxysession.h"

#include <QtConcurrent>

SystemProxySession::SystemProxySession(
    std::unique_ptr<SystemProxyBackend> backend,
    QObject *parent
)
    : QObject(parent),
      backend(std::move(backend))
{
    connect(&operationWatcher, &QFutureWatcher<OperationResult>::finished,
            this, &SystemProxySession::handleOperationFinished);
}

SystemProxySession::~SystemProxySession()
{
    operationWatcher.waitForFinished();
}

bool SystemProxySession::checkConflict(const SystemProxyConfig &config)
{
    return startOperation(Operation::CheckConflict, config);
}

bool SystemProxySession::enable(const SystemProxyConfig &config)
{
    return startOperation(Operation::Enable, config);
}

bool SystemProxySession::disable()
{
    return startOperation(Operation::Disable);
}

bool SystemProxySession::isEnabled() const
{
    return state == State::On;
}

bool SystemProxySession::requiresCleanup() const
{
    return state != State::Off;
}

bool SystemProxySession::isBusy() const
{
    return currentOperation != Operation::None;
}

void SystemProxySession::clearAfterDisconnect()
{
    if (isBusy())
    {
        // A late enable may still write settings. Never reschedule a failed clear.
        clearPending = currentOperation != Operation::Disable;
        return;
    }
    if (requiresCleanup()) disable();
}

void SystemProxySession::clearBeforeShutdown()
{
    disconnect(&operationWatcher, nullptr, this, nullptr);
    if (isBusy())
    {
        operationWatcher.waitForFinished();
        recordChange(operationWatcher.result());
        currentOperation = Operation::None;
    }
    if (requiresCleanup())
    {
        if (backend->clear() == ProxyChangeResult::Success)
            state = State::Off;
        else
            qWarning() << "退出时未能完全清除系统代理，请检查系统网络设置。";
    }
}

bool SystemProxySession::startOperation(Operation operation, const SystemProxyConfig &config)
{
    if (isBusy())
    {
        return false;
    }

    launchOperation(operation, config);
    emit busyChanged(true);
    return true;
}

void SystemProxySession::launchOperation(Operation operation, const SystemProxyConfig &config)
{
    currentOperation = operation;
    SystemProxyBackend *proxyBackend = backend.get();
    operationWatcher.setFuture(QtConcurrent::run(
        [proxyBackend, operation, config]()
        {
            OperationResult result{operation};
            switch (operation)
            {
            case Operation::CheckConflict:
                result.conflict = proxyBackend->hasConflict(config);
                break;
            case Operation::Enable:
                result.change = proxyBackend->apply(config);
                break;
            case Operation::Disable:
                result.change = proxyBackend->clear();
                break;
            case Operation::None:
                break;
            }
            return result;
        }
    ));
}

void SystemProxySession::recordChange(const OperationResult &result)
{
    if (result.operation == Operation::CheckConflict) return;
    if (result.change == ProxyChangeResult::Success)
        state = result.operation == Operation::Enable ? State::On : State::Off;
    else if (result.change == ProxyChangeResult::Partial || requiresCleanup())
        state = State::Incomplete;
}

void SystemProxySession::handleOperationFinished()
{
    const OperationResult result = operationWatcher.result();
    currentOperation = Operation::None;
    recordChange(result);
    const bool shouldClear = clearPending && requiresCleanup();
    clearPending = false;

    // Keep one continuous busy interval while chaining the deferred cleanup.
    if (shouldClear)
        launchOperation(Operation::Disable, {});
    else
        emit busyChanged(false);

    if (result.operation == Operation::CheckConflict)
        emit conflictCheckFinished(result.conflict);
    else
        emit operationFinished(result.operation, result.change);
}
