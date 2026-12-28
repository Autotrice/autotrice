/** @file draw_numcards_test.cpp
 *  @brief DRAW-NUMCARDS: Draw NumCards from colour counts and the biggest graveyard.
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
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

#include <QFile>
#include <QList>
#include <iostream>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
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
    {"green", "Name:Test Green Count\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ X | SpellDescription$ Draw a card for each green creature you control.\nSVar:X:Count$Valid Creature.Green+YouCtrl\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/2\n"},
    {"wolf", "Name:Test Wolf\nManaCost:1 R\nTypes:Creature Wolf\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

/// Real Forge scripts (FORGE_CARDSFOLDER, by file); the tests skip when it is unset.
const char *kRealFiles[] = {"v/visions_of_beyond.txt", "f/freyalise_llanowars_fury.txt", "r/regal_force.txt",
                            "g/greater_good.txt", "d/disciple_of_freyalise_garden_of_freyalise.txt", "r/return_of_the_wildspeaker.txt",
                            "h/hunters_insight.txt"};
const char *kRealNames[] = {"Visions of Beyond", "Freyalise, Llanowar's Fury", "Regal Force", "Greater Good",
                            "Disciple of Freyalise", "Return of the Wildspeaker", "Hunter's Insight"};

bool loadRealScripts(rules::CardScriptLibrary &library)
{
    const QByteArray folder = qgetenv("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        return false;
    }
    for (const char *path : kRealFiles) {
        QFile file(QString::fromLocal8Bit(folder) + QLatin1Char('/') + QLatin1String(path));
        if (!file.open(QIODevice::ReadOnly)) {
            return false;
        }
        library.addScript(QString::fromLatin1(path), QString::fromUtf8(file.readAll()));
    }
    return true;
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Green Count", "Visions of Beyond"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Wolf", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DrawNumCardsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    bool realLoaded = false;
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
        realLoaded = loadRealScripts(server.library);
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

int handSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::HAND)->getCards().size();
}

int count(Server_Player *p, const char *zoneName, const QString &name)
{
    int n = 0;
    for (const Server_Card *c : p->getZones().value(zoneName)->getCards()) {
        n += c->getName() == name ? 1 : 0;
    }
    return n;
}

} // namespace

TEST_F(DrawNumCardsTest, RealScriptsNoLongerReportDrawNumCards)
{
    if (!realLoaded) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    for (const char *name : kRealNames) {
        const auto script = server.library.find(QString::fromLatin1(name)).script;
        ASSERT_NE(script, nullptr) << name;
        const rules::FaceSupport support = rules::checkSupport(script->faces.first());
        for (const rules::AbilitySupport &ab : support.abilities) {
            for (const QString &reason : ab.reasons) {
                EXPECT_FALSE(reason.contains(QLatin1String("Draw.NumCards"))) << name << ": " << ab.reasons.join(", ").toStdString();
            }
        }
    }
}

TEST_F(DrawNumCardsTest, DrawsOneCardForEachGreenCreature)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Green Count", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[0], "Test Wolf", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[1], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    const int hand = handSize(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand + 2) << "two green creatures of yours; the wolf and their bear don't count";
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(DrawNumCardsTest, AutomationOffDrawsNothing)
{
    startGame(false);
    Server_Card *spell = place(players[0], "Test Green Count", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    const int hand = handSize(players[0]);
    resolveCmd(players[0], spell);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(DrawNumCardsTest, RealBigGraveyardDrawsThreeSmallDrawsOne)
{
    if (!realLoaded) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    for (const int graveSize : {3, 20}) {
        if (game) {
            delete game;
            game = nullptr;
        }
        startGame();
        Server_Card *spell = place(players[0], "Visions of Beyond", ZoneNames::HAND);
        ASSERT_NE(spell, nullptr);
        // The biggest graveyard counts, wherever it is.
        for (int i = 0; i < graveSize; ++i) {
            ASSERT_NE(place(players[1], "Forest", ZoneNames::GRAVE), nullptr);
        }
        ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        const int hand = handSize(players[0]);
        ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
        EXPECT_EQ(handSize(players[0]), hand + (graveSize >= 20 ? 3 : 1)) << graveSize;
        GameCommand undo;
        undo.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(players[0], undo), Response::RespOk);
        EXPECT_EQ(handSize(players[0]), hand) << graveSize;
    }
}
