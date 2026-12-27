#include "forgot_password.h"

#include "email_parser.h"

namespace forgotpassword
{

bool hasUsableEmail(const QString &storedEmail)
{
    return !EmailParser::getParsedEmailAddress(storedEmail).isEmpty();
}

RequestOutcome planRequest(bool challengeEnabled, bool userExists, const QString &storedEmail)
{
    if (challengeEnabled) {
        return RequestOutcome::ChallengeEmail;
    }
    if (!userExists) {
        return RequestOutcome::UnknownUser;
    }
    if (!hasUsableEmail(storedEmail)) {
        return RequestOutcome::NoEmail;
    }
    return RequestOutcome::IssueToken;
}

} // namespace forgotpassword
