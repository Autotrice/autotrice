/** @file fizzle_single_target_test.cpp
 *  @brief FIZZLE-SINGLE-TARGET: a single-target spell or ability whose only target became illegal fizzles (608.2b)
 *         instead of being refused. Real Forge scripts from FORGE_CARDSFOLDER.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/rules/unless_spec.h>
#include "game/server_mana.h"
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/rules/script_support.h>

#include <QFile>
#include <QProcessEnvironment>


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
    for (const char *name : {"Murder", "Snakeskin Veil", "Unsummon", "Pacifism", "Prodigal Pyromancer", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class FizzleTest : public ::testing::Test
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
        if (cardsFolder().isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set: these tests play real Forge cards";
        }
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const char *rel : {"m/murder.txt", "s/snakeskin_veil.txt", "u/unsummon.txt", "p/pacifism.txt", "p/prodigal_pyromancer.txt"}) {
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
    Response::ResponseCode moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from,
                                   const char *to)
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

    Server_Card *activateAt(Server_Player *player, Server_Card *source, Server_Card *target)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(false);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedAbility()) {
                EXPECT_EQ(arrowCmd(player, card, players[1], target), Response::RespOk);
                return card;
            }
        }
        ADD_FAILURE() << "no ability on the stack";
        return nullptr;
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString where(const Server_Card *card)
    {
        return card->getZone() ? card->getZone()->getName() : QString();
    }

    /// The arrows from @p spell.
    static QList<Server_Arrow *> arrowsOf(Server_Player *player, const Server_Card *spell)
    {
        QList<Server_Arrow *> out;
        for (Server_Arrow *arrow : player->getArrows()) {
            if (arrow->getStartCard() == spell) {
                out.append(arrow);
            }
        }
        return out;
    }

    /// P0 Murder aimed at P1's bear, then P1's @p response on the bear (resolved), leaving Murder to resolve.
    Server_Card *murderThen(const QString &response, Server_Card *bear)
    {
        Server_Card *murder = aim(players[0], "Murder", bear);
        Server_Card *reply = aim(players[1], response, bear);
        EXPECT_NE(reply, nullptr);
        if (reply) {
            EXPECT_EQ(resolveCmd(players[1], reply), Response::RespOk);
        }
        return murder;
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



TEST_F(FizzleTest, HexproofInResponseFizzlesMurder)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *murder = murderThen("Snakeskin Veil", bear);
    ASSERT_NE(murder, nullptr);
    EXPECT_EQ(resolveCmd(players[0], murder), Response::RespOk) << "fizzles instead of being refused";
    EXPECT_EQ(where(murder), QString(ZoneNames::GRAVE));
    EXPECT_EQ(where(bear), QString(ZoneNames::TABLE));
}

TEST_F(FizzleTest, BouncedTargetFizzlesMurder)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *murder = murderThen("Unsummon", bear);
    ASSERT_NE(murder, nullptr);
    EXPECT_EQ(where(bear), QString(ZoneNames::HAND));
    EXPECT_EQ(murder->getVanishedTargets(), 1);
    EXPECT_EQ(resolveCmd(players[0], murder), Response::RespOk);
    EXPECT_EQ(where(murder), QString(ZoneNames::GRAVE));
    EXPECT_EQ(where(bear), QString(ZoneNames::HAND));
}

TEST_F(FizzleTest, AuraWhoseTargetLeftGoesToTheGraveyard)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = aim(players[0], "Pacifism", bear);
    ASSERT_NE(aura, nullptr);
    Server_Card *bounce = aim(players[1], "Unsummon", bear);
    ASSERT_NE(bounce, nullptr);
    ASSERT_EQ(resolveCmd(players[1], bounce), Response::RespOk);
    EXPECT_EQ(resolveCmd(players[0], aura), Response::RespOk);
    EXPECT_EQ(where(aura), QString(ZoneNames::GRAVE)) << "608.3b";
}

TEST_F(FizzleTest, AbilityOnTheStackFizzlesToo)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *pyro = place(players[0], "Prodigal Pyromancer", ZoneNames::TABLE);
    ASSERT_NE(pyro, nullptr);
    Server_Card *ability = activateAt(players[0], pyro, bear);
    ASSERT_NE(ability, nullptr);
    Server_Card *bounce = aim(players[1], "Unsummon", bear);
    ASSERT_EQ(resolveCmd(players[1], bounce), Response::RespOk);
    EXPECT_EQ(resolveCmd(players[0], ability), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(where(bear), QString(ZoneNames::HAND));
}

TEST_F(FizzleTest, TargetThatWasNeverLegalIsStillRefused)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *veil = aim(players[1], "Snakeskin Veil", bear);
    ASSERT_NE(veil, nullptr);
    ASSERT_EQ(resolveCmd(players[1], veil), Response::RespOk);
    Server_Card *murder = aim(players[0], "Murder", bear); // hexproof already: a mis-drawn arrow
    ASSERT_NE(murder, nullptr);
    ASSERT_EQ(arrowsOf(players[0], murder).size(), 1);
    EXPECT_EQ(arrowsOf(players[0], murder).first()->getDrawnLegality(), Server_Arrow::DrawnLegality::Illegal);
    EXPECT_NE(resolveCmd(players[0], murder), Response::RespOk);
    EXPECT_EQ(where(murder), QString(ZoneNames::STACK));
}

TEST_F(FizzleTest, UndoAfterAFizzleRestoresTheSpell)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *murder = murderThen("Snakeskin Veil", bear);
    ASSERT_NE(murder, nullptr);
    ASSERT_EQ(resolveCmd(players[0], murder), Response::RespOk);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    Server_Card *back = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->getName() == "Murder") {
            back = card;
        }
    }
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(arrowsOf(players[0], back).size(), 1);
    EXPECT_EQ(resolveCmd(players[0], back), Response::RespOk) << "fizzles again";
    EXPECT_EQ(where(back), QString(ZoneNames::GRAVE));
}

TEST_F(FizzleTest, UndoAfterATargetLeftKeepsTheFizzle)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *murder = murderThen("Unsummon", bear);
    ASSERT_NE(murder, nullptr);
    ASSERT_EQ(resolveCmd(players[0], murder), Response::RespOk);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    Server_Card *back = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->getName() == "Murder") {
            back = card;
        }
    }
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(back->getVanishedTargets(), 1);
    EXPECT_EQ(resolveCmd(players[0], back), Response::RespOk);
    EXPECT_EQ(where(back), QString(ZoneNames::GRAVE));
}

TEST_F(FizzleTest, ManualPlayNotesNothing)
{
    startGame(false);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *murder = aim(players[0], "Murder", bear);
    ASSERT_NE(murder, nullptr);
    ASSERT_EQ(arrowsOf(players[0], murder).size(), 1);
    EXPECT_EQ(arrowsOf(players[0], murder).first()->getDrawnLegality(), Server_Arrow::DrawnLegality::Unknown);
    ASSERT_EQ(moveCmd(players[1], {bear}, ZoneNames::TABLE, ZoneNames::HAND), Response::RespOk);
    EXPECT_EQ(murder->getVanishedTargets(), 0);
    EXPECT_EQ(arrowsOf(players[0], murder).size(), 0);
}

} // namespace
