/** @file t8_540_unleash_optional_counter_can_t_block_while_test.cpp
 *  @brief Unleash: the optional +1/+1 counter as the creature enters, and "can't block as long as it has a +1/+1
 *         counter on it", read from the creature's current counters. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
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
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

// This test is standalone (not in grouped-tests.cmake), so it provides the rng the server library references.
RNG_Abstract *rng = nullptr;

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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Rakdos Cackler: a plain Unleash keyword.
    {"cackler", "Name:Test Cackler\nManaCost:B R\nTypes:Creature Devil\nPT:2/2\nK:Unleash\n"},
    {"twice", "Name:Test Unleash Twice\nManaCost:B R\nTypes:Creature Devil\nPT:2/2\nK:Unleash\nK:Unleash\n"},
    {"clash", "Name:Test Unleash Clash\nManaCost:B R\nTypes:Creature Devil\nPT:2/2\nK:Unleash\n"
              "SVar:UnleashChoice:DB$ Draw | NumCards$ 1\n"},
    // Something that puts a +1/+1 counter on a creature later.
    {"plain", "Name:Test Plain\nManaCost:B\nTypes:Creature Human\nPT:2/2\n"},
    // Hardened Scales: one more counter.
    {"scales", "Name:Test Scales\nManaCost:G\nTypes:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
               "ValidCounterType$ P1P1 | ReplaceWith$ AddOneMoreCounters | Description$ Hardened Scales\n"
               "SVar:AddOneMoreCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | "
               "Amount$ X\n"
               "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Cackler", "Test Unleash Twice", "Test Unleash Clash", "Test Scales", "Test Plain"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 45; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class UnleashTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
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
                          .maxPlayers = 2,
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
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone, bool faceDown = false)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        if (faceDown) {
            cmd->mutable_cards_to_move()->mutable_card(0)->set_face_down(true);
        }
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to the battlefield.
    Server_Card *put(Server_Player *player, const QString &name, bool faceDown = false)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, ZoneNames::TABLE, faceDown);
    }

    int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// Answers the open prompt with @p options (empty: decline).
    Response::ResponseCode answer(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    bool hasHaste(const Server_Card *card)
    {
        return combatKeywordsOf(server.library, card).contains(QStringLiteral("Haste"));
    }
};

int p1p1(const Server_Card *card)
{
    return card->getCounter(const_cast<Server_Card *>(card)->counterIdForType(QStringLiteral("+1/+1")));
}

} // namespace

namespace
{
constexpr int kDeclareAttackers = 5;
constexpr int kDeclareBlockers = 6;

Response::ResponseCode
declareAttacker(Server_Player *player, const Server_Card *card, int defender, GameEventStorage &ges)
{
    Command_DeclareAttacker cmd;
    cmd.set_card_id(card->getId());
    cmd.set_defender_player_id(defender);
    ResponseContainer rc(0);
    return player->cmdDeclareAttacker(cmd, rc, ges);
}

Response::ResponseCode declareBlocker(Server_Player *player,
                                      const Server_Card *card,
                                      const Server_Card *attacker,
                                      int attackerPlayer,
                                      GameEventStorage &ges)
{
    Command_DeclareBlocker cmd;
    cmd.set_card_id(card->getId());
    cmd.set_attacker_player_id(attackerPlayer);
    cmd.set_attacker_card_id(attacker->getId());
    ResponseContainer rc(0);
    return player->cmdDeclareBlocker(cmd, rc, ges);
}

void addCounter(Server_Player *player, Server_Card *card, int amount)
{
    Command_SetCardCounter cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_id(card->getId());
    cmd.set_counter_type("+1/+1");
    cmd.set_counter_value(card->getCounter(card->counterIdForType(QStringLiteral("+1/+1"))) + amount);
    ResponseContainer rc(0);
    GameEventStorage ges;
    player->cmdSetCardCounter(cmd, rc, ges);
}
} // namespace

TEST_F(UnleashTest, UnleashParsesIntoAReadableCounterOrNothingChoice)
{
    const auto lookup = server.library.find(QStringLiteral("Test Cackler"));
    ASSERT_NE(lookup.script, nullptr);
    const rules::CardFace &face = lookup.script->faces[lookup.face];
    const rules::EtbChooseSpec spec = rules::EtbChooseSpec::parse(face);
    EXPECT_TRUE(spec.isReadable());
    EXPECT_EQ(spec.branchSvars, (QStringList{"UnleashCounter", "UnleashNone"}));
    const rules::FaceSupport support = rules::checkSupport(face);
    EXPECT_TRUE(support.vetoReasons.isEmpty()) << support.vetoReasons.join(',').toStdString();
    bool seen = false;
    for (const rules::KeywordSupport &kw : support.keywordLines) {
        if (kw.family == QLatin1String("Unleash")) {
            seen = true;
            EXPECT_TRUE(kw.recognised);
            EXPECT_TRUE(kw.reasons.isEmpty()) << kw.reasons.join(',').toStdString();
        }
    }
    EXPECT_TRUE(seen);
}

TEST_F(UnleashTest, ASecondUnleashOrAClashingSvarStaysManual)
{
    const auto twice = server.library.find(QStringLiteral("Test Unleash Twice"));
    ASSERT_NE(twice.script, nullptr);
    const rules::CardFace &twiceFace = twice.script->faces[twice.face];
    EXPECT_FALSE(rules::EtbChooseSpec::parse(twiceFace).present);
    EXPECT_TRUE(twiceFace.statics.isEmpty());
    for (const rules::KeywordSupport &kw : rules::checkSupport(twiceFace).keywordLines) {
        if (kw.family == QLatin1String("Unleash")) {
            EXPECT_TRUE(kw.reasons.contains(QStringLiteral("keyword:Unleash.shape")));
        }
    }
    const auto clash = server.library.find(QStringLiteral("Test Unleash Clash"));
    ASSERT_NE(clash.script, nullptr);
    EXPECT_FALSE(rules::EtbChooseSpec::parse(clash.script->faces[clash.face]).present);
    EXPECT_TRUE(clash.script->faces[clash.face].statics.isEmpty());
}

TEST_F(UnleashTest, YesPutsTheCounterOnAndTheCreatureCannotBlock)
{
    Server_Card *cackler = put(players[0], "Test Cackler");
    ASSERT_NE(cackler, nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->spec.options.size(), 2);
    EXPECT_EQ(pending->spec.options[0].label, QString("+1/+1 counter"));
    EXPECT_EQ(pending->spec.options[1].label, QString("No counter"));
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_EQ(p1p1(cackler), 1);
    EXPECT_EQ(cackler->getPT(), QString("3/3"));

    Server_Card *attacker = put(players[1], "Test Plain");
    game->setActivePlayer(1);
    game->setActivePhase(kDeclareAttackers);
    GameEventStorage ges;
    ASSERT_EQ(declareAttacker(players[1], attacker, 0, ges), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    ResponseContainer crc(0);
    ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, crc, ges), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    GameEventStorage blockGes;
    EXPECT_EQ(declareBlocker(players[0], cackler, attacker, 1, blockGes), Response::RespContextError);
    EXPECT_TRUE(game->getCombat().findAttack(1, attacker->getId())->blockers.isEmpty());
}

TEST_F(UnleashTest, NoLeavesATwoByTwoThatCanBlock)
{
    Server_Card *cackler = put(players[0], "Test Cackler");
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], {1}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p1p1(cackler), 0);
    EXPECT_EQ(cackler->getPT(), QString("2/2"));

    Server_Card *attacker = put(players[1], "Test Plain");
    game->setActivePlayer(1);
    game->setActivePhase(kDeclareAttackers);
    GameEventStorage ges;
    ASSERT_EQ(declareAttacker(players[1], attacker, 0, ges), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    ResponseContainer crc(0);
    ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, crc, ges), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    GameEventStorage blockGes;
    EXPECT_EQ(declareBlocker(players[0], cackler, attacker, 1, blockGes), Response::RespOk);
    EXPECT_EQ(game->getCombat().findAttack(1, attacker->getId())->blockers.size(), 1);
}

TEST_F(UnleashTest, ACounterGainedLaterStopsBlockingToo)
{
    Server_Card *cackler = put(players[0], "Test Cackler");
    ASSERT_EQ(answer(players[0], {1}), Response::RespOk);
    addCounter(players[0], cackler, 1);
    ASSERT_EQ(p1p1(cackler), 1);

    Server_Card *attacker = put(players[1], "Test Plain");
    game->setActivePlayer(1);
    game->setActivePhase(kDeclareAttackers);
    GameEventStorage ges;
    ASSERT_EQ(declareAttacker(players[1], attacker, 0, ges), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    ResponseContainer crc(0);
    ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, crc, ges), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    GameEventStorage blockGes;
    EXPECT_EQ(declareBlocker(players[0], cackler, attacker, 1, blockGes), Response::RespContextError);
}

TEST_F(UnleashTest, OneUndoReversesTheCounter)
{
    Server_Card *cackler = put(players[0], "Test Cackler");
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    ASSERT_EQ(p1p1(cackler), 1);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(p1p1(cackler), 0);
}

TEST_F(UnleashTest, TheCounterCountsHardenedScales)
{
    put(players[0], "Test Scales");
    Server_Card *cackler = put(players[0], "Test Cackler");
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_EQ(p1p1(cackler), 2);
}
