/** @file t8_kw_double_team_test.cpp
 *  @brief Double team (CR 702.153): `K:Double team` reads as the attack trigger it stands for (conjure a duplicate into
 *  the hand, then both lose the keyword); the server resolves it and undo restores both cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/keyword_automation.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"twins", "Name:Test Twins\nManaCost:1 R\nTypes:Creature Human Monk\nPT:2/2\nK:Double team\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Twins", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DoubleTeamGameTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to (a zone name) outside any command.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves @p card from @p player's battlefield to the graveyard.
    static void bury(Server_Player *player, Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, ZoneNames::TABLE), {&move}, zone(player, ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }

    /// Gives @p card on @p player's battlefield +@p amount/+@p amount until end of turn.
    void grow(Server_Player *player, const Server_Card *card, int amount)
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = player->getPlayerId();
        buff.targetCardId = card->getId();
        buff.addPower = amount;
        buff.addToughness = amount;
        game->addEotBuffs({buff});
        recompute();
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned option : options) {
            cmd.add_option(option);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }

    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    void setLife(int a, int b, int c)
    {
        GameEventStorage ges;
        players[0]->changeLife(a - players[0]->getLifeTotal(), ges);
        players[1]->changeLife(b - players[1]->getLifeTotal(), ges);
        players[2]->changeLife(c - players[2]->getLifeTotal(), ges);
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode block(Server_Player *player, const Server_Card *blocker, const Server_Card *attacked)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(players[0]->getPlayerId());
        cmd.set_attacker_card_id(attacked->getId());
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode response = player->cmdDeclareBlocker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmBlockers(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    QStringList keywordsOf(const Server_Card *card)
    {
        return combatKeywordsOf(server.library, card);
    }
};

TEST_F(DoubleTeamGameTest, AttackingConjuresADuplicateAndBothLoseTheKeyword)
{
    startGame();
    Server_Card *twins = put(players[0], "Test Twins");
    ASSERT_NE(twins, nullptr);
    recompute();
    EXPECT_TRUE(keywordsOf(twins).contains(QStringLiteral("Double team")));
    const int handBefore = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], twins, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_EQ(offered.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offered[0], ges), Response::RespOk) << refusalOf(ges).toStdString();
    recompute();
    const QList<Server_Card *> hand = zone(players[0], ZoneNames::HAND)->getCards();
    ASSERT_EQ(int(hand.size()), handBefore + 1);
    Server_Card *duplicate = hand.last();
    EXPECT_EQ(duplicate->getName(), QStringLiteral("Test Twins"));
    EXPECT_FALSE(keywordsOf(twins).contains(QStringLiteral("Double team")));
    // The loss follows the card object: once the duplicate is on the battlefield it has no Double team either.
    CardToMove move;
    move.set_card_id(duplicate->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[0]->moveCard(moveGes, zone(players[0], ZoneNames::HAND), {&move},
                                   zone(players[0], ZoneNames::TABLE), 0, 0),
              Response::RespOk);
    recompute();
    EXPECT_FALSE(keywordsOf(duplicate).contains(QStringLiteral("Double team")));
}

TEST_F(DoubleTeamGameTest, UndoRestoresBothCards)
{
    startGame();
    Server_Card *twins = put(players[0], "Test Twins");
    ASSERT_NE(twins, nullptr);
    recompute();
    const int handBefore = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], twins, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    recompute();
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), handBefore);
    EXPECT_TRUE(keywordsOf(twins).contains(QStringLiteral("Double team")));
}

TEST_F(DoubleTeamGameTest, ACardThatLostTheKeywordDoesNotTriggerAgain)
{
    startGame();
    Server_Card *twins = put(players[0], "Test Twins");
    ASSERT_NE(twins, nullptr);
    recompute();
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], twins, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    recompute();
    // Next combat: the keyword is gone, so attacking offers nothing.
    twins->setTapped(false);
    twins->setAttacking(false);
    game->getCombat().clear();
    game->setActivePhase(kDeclareBlockers);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], twins, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    for (Server_Card *card : offers(players[0])) {
        EXPECT_NE(card->getOfferedTriggerSource(), twins);
    }
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(DoubleTeamGameTest, ACloneConjuresTheCopiedCardNotItself)
{
    startGame();
    Server_Card *twins = put(players[0], "Test Twins");
    ASSERT_NE(twins, nullptr);
    recompute();
    const int handBefore = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], twins, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_EQ(offered.size(), 1);
    // The permanent is a copy of another card by resolution: the duplicate is of the copied card (CR 707.2).
    twins->setCopyOf(QStringLiteral("Test Bear"));
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offered[0], ges), Response::RespOk) << refusalOf(ges).toStdString();
    const QList<Server_Card *> hand = zone(players[0], ZoneNames::HAND)->getCards();
    ASSERT_EQ(int(hand.size()), handBefore + 1);
    EXPECT_EQ(hand.last()->getName(), QStringLiteral("Test Bear"));
}

} // namespace

namespace
{
const char *const TWINS = "Name:Test Twins\nManaCost:1 R\nTypes:Creature Human Monk\nPT:2/2\nK:Double team\n";

QStringList reasonsOf(const QString &text)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    for (const auto &k : s.keywordLines) {
        out += k.reasons;
    }
    return out;
}
} // namespace

TEST(DoubleTeam, TheKeywordBecomesAnAttackTrigger)
{
    const rules::CardFace face = rules::CardScript::parse(QString::fromLatin1(TWINS)).faces[0];
    ASSERT_EQ(face.triggers.size(), 1);
    EXPECT_EQ(face.triggers[0].api, QStringLiteral("Attacks"));
    EXPECT_TRUE(face.triggers[0].param(QStringLiteral("ValidCard")).contains(QStringLiteral("!token")));
    const QString make = face.svars.value(QStringLiteral("DoubleTeamTrig"));
    EXPECT_TRUE(make.contains(QStringLiteral("DB$ MakeCard")));
    EXPECT_TRUE(make.contains(QStringLiteral("Conjure$ True")));
}

TEST(DoubleTeam, AMalformedKeywordLineIsNotRecognisedAsRead)
{
    const QString text =
        QStringLiteral("Name:Bad Twins\nManaCost:1 R\nTypes:Creature Human\nPT:2/2\nK:Double team:2\n");
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const auto &k : s.keywordLines) {
        reasons += k.reasons;
    }
    EXPECT_TRUE(reasons.contains(QStringLiteral("keyword:Double team.shape")));
    const rules::FaceSupport good = rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(TWINS)).faces[0]);
    ASSERT_FALSE(good.keywordLines.isEmpty());
    EXPECT_TRUE(good.keywordLines[0].recognised);
}

TEST(DoubleTeam, TheTriggerIsSupported)
{
    const QStringList r = reasonsOf(QString::fromLatin1(TWINS));
    if (!r.isEmpty()) {
        std::cerr << "error: REASONS " << r.join(QLatin1Char(',')).toStdString() << std::endl;
    }
    EXPECT_TRUE(r.isEmpty());
}

TEST(DoubleTeam, TheRowSaysItRuns)
{
    for (const auto &row : rules::keywordAutomationTable()) {
        if (row.family == QLatin1String("Double team")) {
            EXPECT_EQ(row.kind, rules::KeywordKind::Read);
            return;
        }
    }
    FAIL() << "no Double team row";
}
