/** @file player_hexproof_effect_test.cpp
 *  @brief PLAYER-HEXPROOF-2: a resolving Pump gives a player hexproof or shroud (made-up cards).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_cant_target.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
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
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"hexcloak", "Name:Test Hex Cloak\nManaCost:1 U\nTypes:Instant\n"
                 "A:SP$ Pump | Defined$ You | KW$ Hexproof\n"},
    {"shroudcloak", "Name:Test Shroud Cloak\nManaCost:1 U\nTypes:Instant\n"
                    "A:SP$ Pump | Defined$ You | KW$ Shroud\n"},
    {"longhex", "Name:Test Long Hex\nManaCost:1 U\nTypes:Instant\n"
                "A:SP$ Pump | Defined$ You | KW$ Hexproof | Duration$ UntilYourNextTurn\n"},
    {"grouphex", "Name:Test Group Hex\nManaCost:2 U\nTypes:Instant\n"
                 "A:SP$ Pump | Defined$ You & Valid Permanent.YouCtrl | KW$ Hexproof\n"},
    {"allhex", "Name:Test All Hex\nManaCost:2 U\nTypes:Instant\n"
               "A:SP$ Pump | Defined$ Player | KW$ Hexproof\n"},
    {"qualityhex", "Name:Test Quality Hex\nManaCost:2 U\nTypes:Instant\n"
                   "A:SP$ Pump | Defined$ You | KW$ Hexproof:Card.Black:black\n"},
    {"quake", "Name:Test Quake\nManaCost:2 R\nTypes:Sorcery\n"
              "A:SP$ DamageAll | ValidPlayers$ Player | NumDmg$ 2\n"},
    {"blackbolt", "Name:Test Black Bolt\nManaCost:B\nTypes:Instant\nA:SP$ Tap | ValidTgts$ Creature\n"},
};

/// The Forge cardsfolder: FORGE_CARDSFOLDER is the folder itself, or the Forge checkout root.
QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Shock", "Shock", "Test Hex Cloak", "Test Shroud Cloak", "Test Long Hex", "Test Group Hex",
                             "Test All Hex", "Test Quality Hex", "Test Black Bolt", "Test Bear", "Test Quake"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlayerHexproofEffectTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        if (cardsFolder().isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const char *rel : {"s/shock.txt"}) {
            QFile file(cardsFolder() + QStringLiteral("/") + QString::fromLatin1(rel));
            ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << rel;
            server.library.addScript(rel, QString::fromUtf8(file.readAll()));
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

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode lifeCmd(Server_Player *player, int delta)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(0);
        cmd->set_delta(delta);
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    Response::ResponseCode arrowAtPlayer(Server_Player *from, Server_Card *source, Server_Player *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        return send(from, command);
    }

    /// Puts a @p name spell of @p caster on its stack and points it at @p target (a card of players[1]).
    Server_Card *aim(Server_Player *caster, const QString &name, Server_Card *target)
    {
        Server_Card *spell = place(caster, name, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        if (spell) {
            EXPECT_EQ(arrowCmd(caster, spell, players[1], target), Response::RespOk);
        }
        return spell;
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
};

TEST_F(PlayerHexproofEffectTest, SupportCheckReadsOnlyHexproofAndShroud)
{
    for (const char *name : {"Test Hex Cloak", "Test Shroud Cloak", "Test Long Hex", "Test Group Hex", "Test All Hex",
                             "Test Quality Hex"}) {
        const auto lookup = server.library.find(QString::fromLatin1(name));
        ASSERT_TRUE(lookup) << name;
        const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[lookup.face]);
        EXPECT_TRUE(support.vetoReasons.isEmpty()) << name;
        for (const rules::AbilitySupport &a : support.abilities) {
            EXPECT_TRUE(a.reasons.isEmpty()) << name << ": " << a.reasons.join(", ").toStdString();
        }
    }
    auto parse = [](const char *text) { return rules::ScriptAbility::parse(QString::fromLatin1(text)); };
    EXPECT_TRUE(rules::isPlayerKeywordPump(parse("DB$ Pump | Defined$ You | KW$ Hexproof")));
    EXPECT_TRUE(rules::isPlayerKeywordPump(parse("DB$ Pump | Defined$ Player | KW$ Hexproof & Shroud")));
    EXPECT_FALSE(rules::isPlayerKeywordPump(parse("DB$ Pump | Defined$ You | KW$ Hexproof & Flying")));
    EXPECT_FALSE(rules::isPlayerKeywordPump(parse("DB$ Pump | Defined$ You | KW$ Protection from everything")));
    EXPECT_FALSE(rules::isPlayerKeywordPump(parse("DB$ Pump | ValidTgts$ Player | KW$ Hexproof")));
    EXPECT_FALSE(rules::isPlayerProtectionPump(parse("DB$ Pump | Defined$ You | KW$ Hexproof")))
        << "protection (which stops damage) is not widened";
}

TEST_F(PlayerHexproofEffectTest, HexproofStopsOpponentsNotTheOwner)
{
    startGame();
    Server_Card *cloak = place(players[0], "Test Hex Cloak", ZoneNames::STACK);
    ASSERT_NE(cloak, nullptr);
    ASSERT_EQ(resolveCmd(players[0], cloak), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs()[0].targetPlayerId, players[0]->getPlayerId());
    EXPECT_EQ(game->getEotBuffs()[0].targetCardId, -1);
    Server_Card *own = place(players[0], "Shock", ZoneNames::STACK);
    ASSERT_NE(own, nullptr);
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], own, players[0]).isEmpty());
    Server_Card *theirs = place(players[1], "Shock", ZoneNames::STACK);
    ASSERT_NE(theirs, nullptr);
    const QString refusal = serverrules::cantTargetPlayerRefusal(game, server.library, players[1], theirs, players[0]);
    EXPECT_NE(refusal.indexOf("hexproof"), -1) << refusal.toStdString();
    EXPECT_NE(refusal.indexOf("this turn"), -1) << refusal.toStdString();
    EXPECT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[2], theirs, players[0]).isEmpty());
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[1], theirs, players[2]).isEmpty());
}

TEST_F(PlayerHexproofEffectTest, ShroudStopsEveryoneIncludingTheOwner)
{
    startGame();
    Server_Card *cloak = place(players[0], "Test Shroud Cloak", ZoneNames::STACK);
    ASSERT_NE(cloak, nullptr);
    ASSERT_EQ(resolveCmd(players[0], cloak), Response::RespOk);
    Server_Card *own = place(players[0], "Shock", ZoneNames::STACK);
    ASSERT_NE(own, nullptr);
    EXPECT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], own, players[0]).isEmpty());
    EXPECT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[1], own, players[0]).isEmpty());
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], own, players[1]).isEmpty());
}

TEST_F(PlayerHexproofEffectTest, ARefusedSpellChangesNothingAndDamageStillHappens)
{
    startGame();
    Server_Card *cloak = place(players[0], "Test Hex Cloak", ZoneNames::STACK);
    ASSERT_NE(cloak, nullptr);
    ASSERT_EQ(resolveCmd(players[0], cloak), Response::RespOk);
    const int life = players[0]->getCounters().value(0)->getCount();
    Server_Card *shock = place(players[1], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    ASSERT_EQ(arrowAtPlayer(players[1], shock, players[0]), Response::RespOk);
    EXPECT_EQ(resolveCmd(players[1], shock), Response::RespContextError);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life);
    // Hexproof does not stop damage that doesn't target (CR 702.11): unlike protection from everything.
    Server_Card *quake = place(players[1], "Test Quake", ZoneNames::STACK);
    ASSERT_NE(quake, nullptr);
    ASSERT_EQ(resolveCmd(players[1], quake), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life - 2);
}

TEST_F(PlayerHexproofEffectTest, ASpellAlreadyAimedHasAnIllegalTargetWhenItResolves)
{
    startGame();
    Server_Card *shock = place(players[1], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    ASSERT_EQ(arrowAtPlayer(players[1], shock, players[0]), Response::RespOk);
    Server_Card *cloak = place(players[0], "Test Hex Cloak", ZoneNames::STACK);
    ASSERT_NE(cloak, nullptr);
    ASSERT_EQ(resolveCmd(players[0], cloak), Response::RespOk);
    const int life = players[0]->getCounters().value(0)->getCount();
    resolveCmd(players[1], shock); // CR 608.2b: its only target is illegal now
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life);
}

TEST_F(PlayerHexproofEffectTest, TheBuffEndsWithTheTurn)
{
    startGame();
    Server_Card *cloak = place(players[0], "Test Hex Cloak", ZoneNames::STACK);
    ASSERT_NE(cloak, nullptr);
    ASSERT_EQ(resolveCmd(players[0], cloak), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    game->setActivePlayer(1);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    Server_Card *shock = place(players[1], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[1], shock, players[0]).isEmpty());
}

TEST_F(PlayerHexproofEffectTest, UntilYourNextTurnSurvivesTheEndOfTheTurnAndSaysSo)
{
    startGame();
    Server_Card *cloak = place(players[0], "Test Long Hex", ZoneNames::STACK);
    ASSERT_NE(cloak, nullptr);
    ASSERT_EQ(resolveCmd(players[0], cloak), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    game->setActivePlayer(1);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    Server_Card *shock = place(players[1], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    const QString refusal = serverrules::cantTargetPlayerRefusal(game, server.library, players[1], shock, players[0]);
    EXPECT_FALSE(refusal.isEmpty());
    EXPECT_EQ(refusal.indexOf("this turn"), -1) << refusal.toStdString();
    game->setActivePlayer(0);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[1], shock, players[0]).isEmpty());
}

TEST_F(PlayerHexproofEffectTest, YouAndYourPermanentsGainItAndOneUndoRemovesBoth)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *enemyBear = place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(enemyBear, nullptr);
    Server_Card *cloak = place(players[0], "Test Group Hex", ZoneNames::STACK);
    ASSERT_NE(cloak, nullptr);
    ASSERT_EQ(resolveCmd(players[0], cloak), Response::RespOk);
    int onPlayer = 0;
    int onBear = 0;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        onPlayer += buff.targetPlayerId == players[0]->getPlayerId() && buff.targetCardId == -1;
        onBear += buff.targetPlayerId == players[0]->getPlayerId() && buff.targetCardId == bear->getId();
        EXPECT_NE(buff.targetPlayerId, players[1]->getPlayerId()) << "only your own things";
    }
    EXPECT_EQ(onPlayer, 1);
    EXPECT_EQ(onBear, 1);
    Server_Card *shock = place(players[1], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    EXPECT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[1], shock, players[0]).isEmpty());
    GameCommand undoCommand;
    undoCommand.MutableExtension(Command_UndoResolve::ext);
    EXPECT_EQ(send(players[0], undoCommand), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty()) << "one undo removes the player's and the permanents' buffs";
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[1], shock, players[0]).isEmpty());
}

TEST_F(PlayerHexproofEffectTest, PlayersGainHexproofGivesEveryLivingPlayerOne)
{
    startGame();
    Server_Card *cloak = place(players[0], "Test All Hex", ZoneNames::STACK);
    ASSERT_NE(cloak, nullptr);
    ASSERT_EQ(resolveCmd(players[0], cloak), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 3);
    Server_Card *shock = place(players[1], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    EXPECT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[1], shock, players[2]).isEmpty());
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[1], shock, players[1]).isEmpty());
}

TEST_F(PlayerHexproofEffectTest, QualityHexproofStopsOnlyThatQuality)
{
    startGame();
    Server_Card *quality = place(players[0], "Test Quality Hex", ZoneNames::STACK);
    ASSERT_NE(quality, nullptr);
    ASSERT_EQ(resolveCmd(players[0], quality), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs()[0].addKeywords, (QStringList{"Hexproof:Card.Black:black"}));
    Server_Card *black = place(players[1], "Test Black Bolt", ZoneNames::STACK);
    ASSERT_NE(black, nullptr);
    EXPECT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[1], black, players[0]).isEmpty());
    Server_Card *red = place(players[1], "Shock", ZoneNames::STACK);
    ASSERT_NE(red, nullptr);
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[1], red, players[0]).isEmpty());
}

TEST_F(PlayerHexproofEffectTest, AutomationOffAutomatesNothing)
{
    startGame(false);
    Server_Card *cloak = place(players[0], "Test Hex Cloak", ZoneNames::STACK);
    ASSERT_NE(cloak, nullptr);
    resolveCmd(players[0], cloak);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

} // namespace
