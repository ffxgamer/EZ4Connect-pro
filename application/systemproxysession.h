#ifndef SYSTEMPROXYSESSION_H
#define SYSTEMPROXYSESSION_H

#include <memory>

#include <QFutureWatcher>
#include <QObject>

#include "systemproxybackend.h"

class SystemProxySession : public QObject
{
    Q_OBJECT

public:
    enum class Operation { None, CheckConflict, Enable, Disable };

    explicit SystemProxySession(std::unique_ptr<SystemProxyBackend> backend, QObject *parent = nullptr);
    ~SystemProxySession() override;

    bool checkConflict(const SystemProxyConfig &config);
    bool enable(const SystemProxyConfig &config);
    bool disable();
    bool isEnabled() const;
    bool requiresCleanup() const;
    bool isBusy() const;
    void clearAfterDisconnect();
    void clearBeforeShutdown();

signals:
    void busyChanged(bool busy);
    void conflictCheckFinished(std::optional<bool> conflict);
    void operationFinished(Operation operation, ProxyChangeResult result);

private:
    enum class State { Off, On, Incomplete };

    struct OperationResult
    {
        Operation operation;
        std::optional<bool> conflict;
        ProxyChangeResult change = ProxyChangeResult::Failed;
    };

    bool startOperation(Operation operation, const SystemProxyConfig &config = {});
    void launchOperation(Operation operation, const SystemProxyConfig &config);
    void recordChange(const OperationResult &result);
    void handleOperationFinished();

    std::unique_ptr<SystemProxyBackend> backend;
    QFutureWatcher<OperationResult> operationWatcher;
    Operation currentOperation = Operation::None;
    State state = State::Off;
    bool clearPending = false;
};

#endif // SYSTEMPROXYSESSION_H
