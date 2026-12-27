#ifndef FORGOT_PASSWORD_H
#define FORGOT_PASSWORD_H

#include <QString>

/**
 * @brief Deciding what a forgot-password request does before any reset token is issued.
 *
 * Email is optional at registration, so an account may have no usable address on file. A reset
 * token cannot reach such an account, and the caller is told so with a distinct response instead
 * of being shown a token prompt that can never be completed.
 */
namespace forgotpassword
{

enum class RequestOutcome
{
    ChallengeEmail, ///< ask for the e-mail address on file before doing anything else
    IssueToken,     ///< the account can receive a reset e-mail; issue or renew a token
    UnknownUser,    ///< no such account
    NoEmail         ///< the account has no usable e-mail address on file
};

/// True when @p storedEmail is an address that can receive mail (the legacy empty "@" placeholder is not).
bool hasUsableEmail(const QString &storedEmail);

/**
 * @brief What to answer for @p userName once the server switch and rate limit have allowed the request.
 *
 * When the e-mail challenge is enabled every request is answered with a challenge prompt, even for
 * an unknown name, so the prompt itself does not reveal whether the account exists. The challenge
 * command checks the account and its address.
 */
RequestOutcome planRequest(bool challengeEnabled, bool userExists, const QString &storedEmail);

} // namespace forgotpassword

#endif // FORGOT_PASSWORD_H
