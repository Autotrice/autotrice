#include "email_parser.h"

#include <gtest/gtest.h>

TEST(EmailParserTest, EmptyAddressStaysEmpty)
{
    // Registering without an email must not store a fake "@" shared by every email-less account.
    EXPECT_TRUE(EmailParser::getParsedEmailAddress(QString()).isEmpty());
    EXPECT_TRUE(EmailParser::getParsedEmailAddress(QString("not an email")).isEmpty());
}

TEST(EmailParserTest, ValidAddressIsNormalised)
{
    EXPECT_EQ(EmailParser::getParsedEmailAddress(QString("Some.One+tag@googlemail.com")), QString("SomeOne@gmail.com"));
    EXPECT_EQ(EmailParser::getParsedEmailAddress(QString("a@example.org")), QString("a@example.org"));
}
