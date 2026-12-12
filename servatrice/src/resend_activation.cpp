#include "resend_activation.h"

#include "ratelimiter.h"

namespace resendactivation
{

bool looksLikeEmail(const QString &input)
{
    // Names only hold '@' when an operator allows it in users/allowedpunctuation; handle() tries both then.
    return input.count(QLatin1Char('@')) == 1 && !input.startsWith(QLatin1Char('@')) &&
           !input.endsWith(QLatin1Char('@'));
}

Result handle(const QString &nameOrEmail,
              const QString &address,
              RateLimiter &limiter,
              const Limits &limits,
              const Account &account,
              qint64 now)
{
    Result result;
    if (limiter.recordAttemptAt(QStringLiteral("resend-activation:ip:") + address, limits.perAddress,
                                limits.windowSeconds, now)) {
        result.outcome = Outcome::AddressLimited;
        return result;
    }
    const QString input = nameOrEmail.simplified();
    if (input.isEmpty()) {
        return result;
    }

    QStringList names;
    if (looksLikeEmail(input)) {
        names = account.inactiveNamesForEmail(input);
        if (names.size() > limits.maxAccountsPerEmail) {
            names = names.mid(0, limits.maxAccountsPerEmail);
        }
    }
    const QString byName = account.inactiveName(input);
    if (!byName.isEmpty() && !names.contains(byName, Qt::CaseInsensitive)) {
        names.append(byName);
    }

    for (const QString &name : names) {
        // Silently capped: reporting it would tell the caller the account exists.
        if (limiter.recordAttemptAt(QStringLiteral("resend-activation:user:") + name.toLower(), limits.perAccount,
                                    limits.windowSeconds, now)) {
            continue;
        }
        if (account.resend(name)) {
            result.sentTo.append(name);
        }
    }
    return result;
}

} // namespace resendactivation
