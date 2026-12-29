/** @file target_keywords_test.cpp
 *  @brief Targeting reads Shroud, Hexproof and Ward (TARGET-KW).
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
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
    {"warden", "Name:Test Warden\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Ward:2\n"},
    {"shroud", "Name:Test Shrouded\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Shroud\n"},
    {"hex", "Name:Test Hexed\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Hexproof\n"},
    {"plain", "Name:Test Plain\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt",
     "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature | TgtPrompt$ Choose a creature\n"},
    {"whitebolt", "Name:Test White Bolt\nManaCost:W\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature | TgtPrompt$ "
                  "Choose a creature\n"},
    {"hexfrom", "Name:Test Hex From Red\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Hexproof:Card.Red:red\n"},
    {"wardlife", "Name:Test Ward Life\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Ward:PayLife<2>\n"},
    {"hexgranter", "Name:Test Hex Granter\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"
                   "S:Mode$ Continuous | Affected$ Creature.Other+YouCtrl | AddKeyword$ Hexproof | Description$ Other "
                   "creatures you control have hexproof.\n"},
    {"hexfromgranter", "Name:Test Hex From Granter\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"
                       "S:Mode$ Continuous | Affected$ Creature.Other+YouCtrl | AddKeyword$ Hexproof:Card.Red:red | "
                       "Description$ Other creatures you control have hexproof from red.\n"},
    {"shroudgranter", "Name:Test Shroud Granter\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"
                      "S:Mode$ Continuous | Affected$ Creature.Other+YouCtrl | AddKeyword$ Shroud | Description$ Other "
                      "creatures you control have shroud.\n"},
    {"wardgranter", "Name:Test Ward Granter\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"
                    "S:Mode$ Continuous | Affected$ Creature.Other+YouCtrl | AddKeyword$ Ward:2 | Description$ Other "
                    "creatures you control have ward {2}.\n"},
    {"progranter", "Name:Test Pro Granter\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"
                   "S:Mode$ Continuous | Affected$ Creature.Other+YouCtrl | AddKeyword$ Protection:Card.Red:red | "
                   "Description$ Other creatures you control have protection from red.\n"},
    {"proexcept", "Name:Test Pro Except\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"
                  "S:Mode$ Continuous | Affected$ Creature.Other+YouCtrl | AddKeyword$ Protection:Card.Red:red:Instant "
                  "| Description$ Other creatures you control have protection from red except from instants.\n"},
    {"redsorcery", "Name:Test Red Sorcery\nManaCost:R\nTypes:Sorcery\nA:SP$ Destroy | ValidTgts$ Creature | TgtPrompt$ "
                   "Choose a creature\n"},
    {"shock", "Name:Test Shock\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | TgtPrompt$ "
              "Choose a target\n"},
    {"proplayer", "Name:Test Player Ward\nManaCost:2\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ You | AddKeyword$ Protection:Player.Opponent:each of your opponents "
                  "| Description$ You have protection from each of your opponents.\n"},
    {"flashgranter", "Name:Test Flash Granter\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"
                     "S:Mode$ Continuous | Affected$ Creature.YouOwn | AffectedZone$ Hand | AddKeyword$ Flash | "
                     "Description$ Creature cards in your hand have flash.\n"},
    {"sorcery", "Name:Test Sorcery\nManaCost:2\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"raid", "Name:Test Raid\nManaCost:2 W\nTypes:Sorcery\n"
             "A:SP$ Charm | Choices$ DBKill,DBGain\n"
             "SVar:DBKill:DB$ Destroy | ValidTgts$ Artifact | TgtPrompt$ Choose an artifact.\n"
             "SVar:DBGain:DB$ GainLife | LifeAmount$ 1 | SpellDescription$ Gain 1 life.\n"},
    {"wardart", "Name:Test Ward Artifact\nManaCost:2\nTypes:Artifact\nK:Ward:2\n"},
    {"wardhybrid", "Name:Test Ward Hybrid\nManaCost:2\nTypes:Artifact\nK:Ward:W/U\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Warden",         "Test Shrouded",     "Test Hexed",         "Test Plain",
                             "Test Hex From Red",   "Test Ward Life",    "Test Hex Granter",   "Test Hex From Granter",
                             "Test Shroud Granter", "Test Ward Granter", "Test Pro Granter",   "Test Pro Except",
                             "Test Player Ward",    "Test Red Sorcery",  "Test Flash Granter", "Test Sorcery",
                             "Test Shock",          "Test Shock",        "Test Bolt",          "Test Bolt",
                             "Test Bolt",           "Test White Bolt",   "Test White Bolt",    "Test Raid",
                             "Test Ward Artifact",  "Test Ward Hybrid"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TargetKeywordsTest : public ::testing::Test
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

    /// Answers the open prompt @p promptId with the options at @p indexes, as the server listed them (0-based).
    Response::ResponseCode
    answerPrompt(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> indexes)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(promptId);
        for (const unsigned index : indexes) {
            cmd->add_option(index);
        }
        return send(player, command);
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

    /// Puts the @p name spell of @p caster on their stack and points it at @p target of @p targetPlayer.
    Server_Card *aimSpell(Server_Player *caster, const QString &name, Server_Player *targetPlayer, Server_Card *target)
    {
        Server_Card *spell = place(caster, name, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        if (spell) {
            EXPECT_EQ(arrowCmd(caster, spell, targetPlayer, target), Response::RespOk);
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

/// Puts a Bolt of @p caster on its stack, points it at @p target and resolves it.
#define CAST_AT(caster, target, out)                                                                                   \
    Server_Card *out = place(caster, "Test Bolt", ZoneNames::STACK);                                                   \
    ASSERT_NE(out, nullptr);                                                                                           \
    ASSERT_EQ(arrowCmd(caster, out, players[1], target), Response::RespOk)

TEST_F(TargetKeywordsTest, ShroudAndHexproofRefuseOpponentsWithAReason)
{
    startGame();
    Server_Card *shrouded = place(players[1], "Test Shrouded", ZoneNames::TABLE);
    Server_Card *hexed = place(players[1], "Test Hexed", ZoneNames::TABLE);
    Server_Card *plain = place(players[1], "Test Plain", ZoneNames::TABLE);
    {
        CAST_AT(players[0], shrouded, bolt);
        EXPECT_NE(resolveCmd(players[0], bolt), Response::RespOk) << "Shroud: nobody may target it";
    }
    {
        CAST_AT(players[0], hexed, bolt);
        EXPECT_NE(resolveCmd(players[0], bolt), Response::RespOk) << "Hexproof: not an opponent";
    }
    {
        CAST_AT(players[0], plain, bolt);
        EXPECT_EQ(resolveCmd(players[0], bolt), Response::RespOk);
        EXPECT_EQ(plain->getZone()->getName(), QString(ZoneNames::GRAVE));
    }
}

TEST_F(TargetKeywordsTest, WardOffersAnUnlessPayCounter)
{
    startGame();
    Server_Card *warden = place(players[1], "Test Warden", ZoneNames::TABLE);
    CAST_AT(players[0], warden, bolt);
    ASSERT_EQ(offers(players[1]).size(), 1) << "the Ward trigger is offered to the permanent's controller";
    Server_Card *offer = offers(players[1])[0];
    ASSERT_EQ(resolveCmd(players[1], offer), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(pending->responderId, players[0]->getPlayerId()) << "the targeting spell's controller pays";
    Command_PromptResponse decline;
    decline.set_prompt_id(pending->promptId);
    decline.add_option(1);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[0]->cmdPromptResponse(decline, rc2, ges), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::GRAVE)) << "declined: countered";
    Command_UndoResolve undo;
    GameEventStorage undoGes;
    EXPECT_EQ(players[1]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
}

TEST_F(TargetKeywordsTest, PayingWardKeepsTheSpell)
{
    startGame();
    Server_Card *warden = place(players[1], "Test Warden", ZoneNames::TABLE);
    CAST_AT(players[0], warden, bolt);
    const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
    ASSERT_GE(colorless, 0);
    EXPECT_TRUE(players[0]->getCounters().value(colorless)->setCount(2));
    ASSERT_EQ(resolveCmd(players[1], offers(players[1])[0]), Response::RespOk);
    Command_PromptResponse pay;
    pay.set_prompt_id(game->getPendingResolve()->promptId);
    pay.add_option(0);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[0]->cmdPromptResponse(pay, rc2, ges), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 0);
}

TEST_F(TargetKeywordsTest, AutomationOffOffersNothing)
{
    startGame(false);
    Server_Card *warden = place(players[1], "Test Warden", ZoneNames::TABLE);
    CAST_AT(players[0], warden, bolt);
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(TargetKeywordsTest, GrantedHexproofStopsOpponentsButNotTheController)
{
    startGame();
    Server_Card *plain = place(players[1], "Test Plain", ZoneNames::TABLE);
    ASSERT_NE(place(players[1], "Test Hex Granter", ZoneNames::TABLE), nullptr);
    {
        Server_Card *bolt = aimSpell(players[0], "Test Bolt", players[1], plain);
        ASSERT_NE(bolt, nullptr);
        EXPECT_NE(resolveCmd(players[0], bolt), Response::RespOk) << "granted Hexproof stops an opponent";
        EXPECT_EQ(plain->getZone()->getName(), QString(ZoneNames::TABLE));
    }
    {
        Server_Card *own = aimSpell(players[1], "Test Bolt", players[1], plain);
        ASSERT_NE(own, nullptr);
        EXPECT_EQ(resolveCmd(players[1], own), Response::RespOk) << "Hexproof does not stop its controller";
    }
}

TEST_F(TargetKeywordsTest, GrantedShroudStopsEveryone)
{
    startGame();
    Server_Card *plain = place(players[1], "Test Plain", ZoneNames::TABLE);
    ASSERT_NE(place(players[1], "Test Shroud Granter", ZoneNames::TABLE), nullptr);
    {
        Server_Card *bolt = aimSpell(players[0], "Test Bolt", players[1], plain);
        ASSERT_NE(bolt, nullptr);
        EXPECT_NE(resolveCmd(players[0], bolt), Response::RespOk) << "granted Shroud stops an opponent";
    }
    {
        Server_Card *own = aimSpell(players[1], "Test Bolt", players[1], plain);
        ASSERT_NE(own, nullptr);
        EXPECT_NE(resolveCmd(players[1], own), Response::RespOk) << "Shroud also stops its controller";
    }
}

TEST_F(TargetKeywordsTest, HexproofFromAQualityStopsOnlyThatQuality)
{
    startGame();
    Server_Card *hexed = place(players[1], "Test Hex From Red", ZoneNames::TABLE);
    {
        Server_Card *bolt = aimSpell(players[0], "Test Bolt", players[1], hexed); // red
        ASSERT_NE(bolt, nullptr);
        EXPECT_NE(resolveCmd(players[0], bolt), Response::RespOk) << "Hexproof from red stops a red spell";
        EXPECT_EQ(hexed->getZone()->getName(), QString(ZoneNames::TABLE));
    }
    {
        Server_Card *white = aimSpell(players[0], "Test White Bolt", players[1], hexed);
        ASSERT_NE(white, nullptr);
        EXPECT_EQ(resolveCmd(players[0], white), Response::RespOk) << "a white spell is not stopped";
    }
}

TEST_F(TargetKeywordsTest, GrantedProtectionFromRedStopsOnlyRed)
{
    startGame();
    Server_Card *plain = place(players[1], "Test Plain", ZoneNames::TABLE);
    ASSERT_NE(place(players[1], "Test Pro Granter", ZoneNames::TABLE), nullptr);
    {
        Server_Card *bolt = aimSpell(players[0], "Test Bolt", players[1], plain); // red
        ASSERT_NE(bolt, nullptr);
        EXPECT_NE(resolveCmd(players[0], bolt), Response::RespOk) << "granted protection from red stops a red spell";
        EXPECT_EQ(plain->getZone()->getName(), QString(ZoneNames::TABLE));
    }
    {
        Server_Card *white = aimSpell(players[0], "Test White Bolt", players[1], plain);
        ASSERT_NE(white, nullptr);
        EXPECT_EQ(resolveCmd(players[0], white), Response::RespOk) << "a white spell is not stopped";
    }
}

TEST_F(TargetKeywordsTest, GrantedHexproofFromAQualityStopsOnlyThatQuality)
{
    startGame();
    Server_Card *plain = place(players[1], "Test Plain", ZoneNames::TABLE);
    ASSERT_NE(place(players[1], "Test Hex From Granter", ZoneNames::TABLE), nullptr);
    {
        Server_Card *bolt = aimSpell(players[0], "Test Bolt", players[1], plain); // red
        ASSERT_NE(bolt, nullptr);
        EXPECT_NE(resolveCmd(players[0], bolt), Response::RespOk) << "granted Hexproof from red stops a red spell";
    }
    {
        Server_Card *white = aimSpell(players[0], "Test White Bolt", players[1], plain);
        ASSERT_NE(white, nullptr);
        EXPECT_EQ(resolveCmd(players[0], white), Response::RespOk) << "a white spell is not stopped";
    }
}

TEST_F(TargetKeywordsTest, WardAsksForATargetPickedInAPrompt)
{
    // A modal spell's targets are asked when it resolves (no arrow): Ward must still trigger for them.
    startGame();
    Server_Card *warded = place(players[1], "Test Ward Artifact", ZoneNames::TABLE);
    ASSERT_NE(warded, nullptr);
    Server_Card *spell = place(players[0], "Test Raid", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage castGes;
    game->openCastChoices(castGes);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PromptSpec modes = game->getPendingResolve()->spec;
    ASSERT_TRUE(modes.charmMode);
    int killMode = -1;
    for (int i = 0; i < modes.options.size(); ++i) {
        if (modes.options[i].key == "DBKill") {
            killMode = i;
        }
    }
    ASSERT_GE(killMode, 0);
    ASSERT_EQ(answerPrompt(players[0], game->getPendingResolve()->promptId, {unsigned(killMode)}), Response::RespOk);

    // Mana for Ward {2}, so the cost is payable and the question is asked.
    const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
    ASSERT_GE(colorless, 0);
    players[0]->getCounters().value(colorless)->setCount(2);

    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the target is asked at resolve";
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    int target = -1;
    const QList<PromptOption> options = game->getPendingResolve()->spec.options;
    for (int i = 0; i < options.size(); ++i) {
        if (options[i].cardId == warded->getId()) {
            target = i;
        }
    }
    ASSERT_GE(target, 0);
    ASSERT_EQ(answerPrompt(players[0], game->getPendingResolve()->promptId, {unsigned(target)}), Response::RespOk);

    ASSERT_NE(game->getPendingResolve(), nullptr) << "Ward asks the spell's controller to pay";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains("Ward"));

    // Declining counters the spell: the artifact stays, nothing of the spell happens.
    ASSERT_EQ(answerPrompt(players[0], game->getPendingResolve()->promptId, {1}), Response::RespOk);
    EXPECT_EQ(warded->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::GRAVE)) << "unpaid Ward counters the spell";
}

TEST_F(TargetKeywordsTest, PayingWardForAPromptPickedTargetLetsTheSpellResolve)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Ward Artifact", ZoneNames::TABLE);
    ASSERT_NE(warded, nullptr);
    Server_Card *spell = place(players[0], "Test Raid", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage castGes;
    game->openCastChoices(castGes);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    int killMode = -1;
    for (int i = 0; i < game->getPendingResolve()->spec.options.size(); ++i) {
        if (game->getPendingResolve()->spec.options[i].key == "DBKill") {
            killMode = i;
        }
    }
    ASSERT_GE(killMode, 0);
    ASSERT_EQ(answerPrompt(players[0], game->getPendingResolve()->promptId, {unsigned(killMode)}), Response::RespOk);
    const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
    ASSERT_GE(colorless, 0);
    players[0]->getCounters().value(colorless)->setCount(2);

    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    int target = -1;
    const QList<PromptOption> options = game->getPendingResolve()->spec.options;
    for (int i = 0; i < options.size(); ++i) {
        if (options[i].cardId == warded->getId()) {
            target = i;
        }
    }
    ASSERT_GE(target, 0);
    ASSERT_EQ(answerPrompt(players[0], game->getPendingResolve()->promptId, {unsigned(target)}), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);

    ASSERT_EQ(answerPrompt(players[0], game->getPendingResolve()->promptId, {0}), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 0) << "the Ward cost was paid";
    EXPECT_EQ(warded->getZone()->getName(), QString(ZoneNames::GRAVE)) << "paid: the spell still resolves";
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(TargetKeywordsTest, WardForAPromptPickedTargetIsAskedWithAShortPool)
{
    // One mana floating is short of Ward {2}, but the caster may still have untapped lands: the server must ask,
    // not decide from the pool alone that the cost is unpayable and counter the spell.
    startGame();
    Server_Card *warded = place(players[1], "Test Ward Artifact", ZoneNames::TABLE);
    ASSERT_NE(warded, nullptr);
    ASSERT_NE(place(players[0], "Forest", ZoneNames::TABLE), nullptr); // untapped: the pool does not count it
    Server_Card *spell = place(players[0], "Test Raid", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage castGes;
    game->openCastChoices(castGes);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    int killMode = -1;
    for (int i = 0; i < game->getPendingResolve()->spec.options.size(); ++i) {
        if (game->getPendingResolve()->spec.options[i].key == "DBKill") {
            killMode = i;
        }
    }
    ASSERT_GE(killMode, 0);
    ASSERT_EQ(answerPrompt(players[0], game->getPendingResolve()->promptId, {unsigned(killMode)}), Response::RespOk);
    const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
    ASSERT_GE(colorless, 0);
    players[0]->getCounters().value(colorless)->setCount(1);

    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    int target = -1;
    const QList<PromptOption> options = game->getPendingResolve()->spec.options;
    for (int i = 0; i < options.size(); ++i) {
        if (options[i].cardId == warded->getId()) {
            target = i;
        }
    }
    ASSERT_GE(target, 0);
    ASSERT_EQ(answerPrompt(players[0], game->getPendingResolve()->promptId, {unsigned(target)}), Response::RespOk);

    ASSERT_NE(game->getPendingResolve(), nullptr) << "the caster is asked even though the pool is short";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());

    // Declining counters the spell.
    ASSERT_EQ(answerPrompt(players[0], game->getPendingResolve()->promptId, {1}), Response::RespOk);
    EXPECT_EQ(warded->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(TargetKeywordsTest, PayingWardForAPromptPickedTargetWithAPaymentChoiceLetsItResolve)
{
    // Ward {W/U} with both colours floating: the server can't choose the payment, so the caster is asked and pays
    // by hand instead of the spell being countered.
    startGame();
    Server_Card *warded = place(players[1], "Test Ward Hybrid", ZoneNames::TABLE);
    ASSERT_NE(warded, nullptr);
    Server_Card *spell = place(players[0], "Test Raid", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage castGes;
    game->openCastChoices(castGes);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    int killMode = -1;
    for (int i = 0; i < game->getPendingResolve()->spec.options.size(); ++i) {
        if (game->getPendingResolve()->spec.options[i].key == "DBKill") {
            killMode = i;
        }
    }
    ASSERT_GE(killMode, 0);
    ASSERT_EQ(answerPrompt(players[0], game->getPendingResolve()->promptId, {unsigned(killMode)}), Response::RespOk);
    for (const QChar color : {QLatin1Char('W'), QLatin1Char('U')}) {
        const int id = ManaTapper::counterIdFor(players[0], color);
        ASSERT_GE(id, 0);
        players[0]->getCounters().value(id)->setCount(1);
    }

    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    int target = -1;
    const QList<PromptOption> options = game->getPendingResolve()->spec.options;
    for (int i = 0; i < options.size(); ++i) {
        if (options[i].cardId == warded->getId()) {
            target = i;
        }
    }
    ASSERT_GE(target, 0);
    ASSERT_EQ(answerPrompt(players[0], game->getPendingResolve()->promptId, {unsigned(target)}), Response::RespOk);

    ASSERT_NE(game->getPendingResolve(), nullptr) << "a payment choice still asks the caster";
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    ASSERT_EQ(answerPrompt(players[0], game->getPendingResolve()->promptId, {0}), Response::RespOk);
    EXPECT_EQ(warded->getZone()->getName(), QString(ZoneNames::GRAVE)) << "paid: the Raid's mode still resolves";
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(TargetKeywordsTest, GrantedWardOffersAnUnlessPayCounter)
{
    startGame();
    Server_Card *plain = place(players[1], "Test Plain", ZoneNames::TABLE);
    ASSERT_NE(place(players[1], "Test Ward Granter", ZoneNames::TABLE), nullptr);
    ASSERT_NE(aimSpell(players[0], "Test Bolt", players[1], plain), nullptr);
    ASSERT_EQ(offers(players[1]).size(), 1) << "the granted Ward triggers";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(resolveCmd(players[1], offers(players[1])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
}

TEST_F(TargetKeywordsTest, NonManaWardIsPaidWithLife)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Ward Life", ZoneNames::TABLE);
    Server_Card *bolt = aimSpell(players[0], "Test Bolt", players[1], warded);
    ASSERT_NE(bolt, nullptr);
    ASSERT_EQ(offers(players[1]).size(), 1);
    ASSERT_EQ(resolveCmd(players[1], offers(players[1])[0]), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    Command_PromptResponse pay;
    pay.set_prompt_id(pending->promptId);
    pay.add_option(0);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    const int life = players[0]->getCounters().value(0)->getCount();
    ASSERT_EQ(players[0]->cmdPromptResponse(pay, rc2, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life - 2) << "Ward {PayLife<2>}";
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::STACK)) << "paid: the spell stays";
}

TEST_F(TargetKeywordsTest, ProtectionExceptionLetsTheNamedSourceThrough)
{
    startGame();
    Server_Card *plain = place(players[1], "Test Plain", ZoneNames::TABLE);
    ASSERT_NE(place(players[1], "Test Pro Except", ZoneNames::TABLE), nullptr)
        << "protection from red except instants is grantable";
    {
        Server_Card *sorcery = aimSpell(players[0], "Test Red Sorcery", players[1], plain); // red, not an instant
        ASSERT_NE(sorcery, nullptr);
        EXPECT_NE(resolveCmd(players[0], sorcery), Response::RespOk) << "still protected from a red sorcery";
        EXPECT_EQ(plain->getZone()->getName(), QString(ZoneNames::TABLE));
    }
    {
        Server_Card *bolt = aimSpell(players[0], "Test Bolt", players[1], plain); // red instant: the exception
        ASSERT_NE(bolt, nullptr);
        EXPECT_EQ(resolveCmd(players[0], bolt), Response::RespOk);
    }
}

TEST_F(TargetKeywordsTest, PlayerProtectionFromOpponents)
{
    startGame();
    ASSERT_NE(place(players[1], "Test Player Ward", ZoneNames::TABLE), nullptr);
    {
        Server_Card *shock = place(players[0], "Test Shock", ZoneNames::STACK);
        ASSERT_NE(shock, nullptr);
        ASSERT_EQ(arrowAtPlayer(players[0], shock, players[1]), Response::RespOk);
        EXPECT_NE(resolveCmd(players[0], shock), Response::RespOk)
            << "an opponent's spell can't target the protected player";
    }
    {
        Server_Card *own = place(players[1], "Test Shock", ZoneNames::STACK);
        ASSERT_NE(own, nullptr);
        ASSERT_EQ(arrowAtPlayer(players[1], own, players[1]), Response::RespOk);
        EXPECT_EQ(resolveCmd(players[1], own), Response::RespOk)
            << "protection from opponents doesn't stop the player's own spell";
    }
}

TEST_F(TargetKeywordsTest, GrantedFlashAllowsInstantSpeed)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Plain", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    const int caster = players[1]->getPlayerId();
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, caster, bear).isEmpty())
        << "without Flash a creature can't be cast during the opponent's turn";
    ASSERT_NE(place(players[1], "Test Flash Granter", ZoneNames::TABLE), nullptr);
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, caster, bear).isEmpty())
        << "granted Flash allows it at instant speed";
}

} // namespace
