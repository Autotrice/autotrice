#ifndef RESEND_ACTIVATION_H
#define RESEND_ACTIVATION_H

#include <QString>
#include <QStringList>
#include <functional>

class RateLimiter;

/**
 * @brief The pre-login "send my activation e-mail again" request (Command_ResendActivation).
 *
 * The caller gives a user name or an e-mail address. Every inactive account it names gets a fresh token (the old
 * one stops working) and a new activation e-mail. The answer is the same whether or not anything matched, so the
 * command can't be used to find out which names or e-mails are registered: only the per-address limit is reported,
 * and the per-account limit is applied silently.
 */
namespace resendactivation
{

struct Limits
{
    int perAddress = 3; ///< requests per IP address in the window
    int perAccount = 3; ///< e-mails per account in the window
    int windowSeconds = 3600;
    int maxAccountsPerEmail = 5; ///< inactive accounts one e-mail address can resend for at once
};

/** @brief What the handler reads and does; the server binds these to its database. */
struct Account
{
    /// Inactive account names for an e-mail address (empty when none).
    std::function<QStringList(const QString &email)> inactiveNamesForEmail;
    /// The account's stored name when @p name is an inactive account, otherwise an empty string.
    std::function<QString(const QString &name)> inactiveName;
    /// Issue a fresh token and queue the activation e-mail; false on a database error.
    std::function<bool(const QString &name)> resend;
};

enum class Outcome
{
    Answered,      ///< the uniform "if that account exists and isn't activated, an e-mail is on its way"
    AddressLimited ///< too many requests from this address
};

struct Result
{
    Outcome outcome = Outcome::Answered;
    QStringList sentTo; ///< accounts that got an e-mail, for the audit log only; never shown to the caller
};

/** @brief True when @p input reads as an e-mail address rather than a user name. */
bool looksLikeEmail(const QString &input);

Result handle(const QString &nameOrEmail,
              const QString &address,
              RateLimiter &limiter,
              const Limits &limits,
              const Account &account,
              qint64 now);

} // namespace resendactivation

#endif
