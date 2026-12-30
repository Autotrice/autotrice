/** @file partner_with_tutor_test.cpp
 *  @brief G13: Partner with enters-the-battlefield tutor (52 cards): G13: Partner with enters-the-battlefield tutor (52
 * cards) Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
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
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"pir", "Name:Test Pir, Rascal\nManaCost:2 G\nTypes:Legendary Creature Human\nPT:1/1\n"
            "K:Partner with:Test Toothy, Friend:Toothy\n"},
    {"toothy", "Name:Test Toothy, Friend\nManaCost:1 G\nTypes:Legendary Creature Imp\nPT:1/1\n"
               "K:Partner with:Test Pir, Rascal:Pir\n"},
    {"decoy", "Name:Test Toothy Decoy\nManaCost:1 G\nTypes:Legendary Creature Imp\nPT:1/1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Pir, Rascal", "main");
    deck.addCard("Test Toothy, Friend", "main");
    deck.addCard("Test Toothy Decoy", "main");
    for (int i = 0; i < 27; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PartnerWithTutorTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

/// Casts-free entry through the command path, which is what offers enters triggers.
void enter(Server_Player *player, const QString &name)
{
    Server_Card *card = nullptr;
    for (Server_Card *c : player->getZones().value(ZoneNames::DECK)->getCards()) {
        if (c->getName() == name) {
            CardToMove move;
            move.set_card_id(player->getZones().value(ZoneNames::DECK)->getCards().indexOf(c));
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, player->getZones().value(ZoneNames::DECK), {&move},
                                       player->getZones().value(ZoneNames::HAND), 0, 0),
                      Response::RespOk);
            break;
        }
    }
    for (Server_Card *c : player->getZones().value(ZoneNames::HAND)->getCards()) {
        if (c->getName() == name) {
            card = c;
        }
    }
    ASSERT_NE(card, nullptr);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(player->getPlayerId());
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
    cmd->set_target_player_id(player->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_x(0);
    cmd->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
}

int count(Server_Player *player, const char *zoneName)
{
    return player->getZones().value(zoneName)->getCards().size();
}

bool inZone(Server_Player *player, const char *zoneName, const QString &name)
{
    for (Server_Card *card : player->getZones().value(zoneName)->getCards()) {
        if (card->getName() == name) {
            return true;
        }
    }
    return false;
}

Server_Card *offerOn(Server_Player *player)
{
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            return card;
        }
    }
    return nullptr;
}

void aim(Server_Player *caster, Server_Card *source, Server_Player *target)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(caster->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(source->getId());
    cmd.set_target_player_id(target->getPlayerId());
    cmd.set_target_card_id(-1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

TEST(PartnerWithSupport, TheKeywordIsRecognisedAndItsTriggerIsSupported)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Sample, Pir\nManaCost:2 G\nTypes:Legendary Creature Human\nPT:1/1\n"
                       "K:Partner with:Toothy, Imaginary Friend:Toothy\n"));
    const rules::FaceSupport s = rules::checkSupport(script.faces.first());
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
    for (const auto &k : s.keywordLines) {
        EXPECT_TRUE(k.recognised) << k.family.toStdString();
        EXPECT_TRUE(k.reasons.isEmpty());
    }
}

TEST(PartnerWithSupport, UnsupportedNamesAreRefusedWithAReason)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Sample, Dot\nManaCost:2 G\nTypes:Legendary Creature Human\nPT:1/1\n"
                       "K:Partner with:Dr. Dot:Dot\n"));
    const rules::FaceSupport s = rules::checkSupport(script.faces.first());
    EXPECT_TRUE(s.abilities.isEmpty()) << "no enters trigger is made for the name";
    ASSERT_EQ(s.keywordLines.size(), 1);
    EXPECT_TRUE(s.keywordLines[0].reasons.contains(QStringLiteral("keyword:Partner with.name")));
}

TEST_F(PartnerWithTutorTest, TargetPlayerFindsTheNamedPartnerAndShuffles)
{
    startGame();
    enter(players[0], "Test Pir, Rascal");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr) << "entering offers the partner trigger";
    aim(players[0], offer, players[1]); // another player is the target: they search their own library
    const int handB = count(players[1], ZoneNames::HAND);
    const int deckB = count(players[1], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_GE(request.prompt().options_size(), 1) << "the target is asked, not left to do it by hand";
    EXPECT_EQ(request.prompt().options_size(), 1) << "only the named card is a legal pick (not the decoy)";
    EXPECT_EQ(count(players[1], ZoneNames::HAND), handB) << "nothing moves until the target answers";
    Command_PromptResponse reply;
    reply.set_prompt_id(request.prompt().prompt_id());
    reply.add_option(0);
    ResponseContainer rc(0);
    GameEventStorage wrong;
    EXPECT_NE(players[0]->cmdPromptResponse(reply, rc, wrong), Response::RespOk) << "only the target answers";
    GameEventStorage done;
    ASSERT_EQ(players[1]->cmdPromptResponse(reply, rc, done), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), handB + 1);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deckB - 1);
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, QStringLiteral("Test Toothy, Friend")));
    EXPECT_FALSE(inZone(players[1], ZoneNames::HAND, QStringLiteral("Test Toothy Decoy")));
}

TEST_F(PartnerWithTutorTest, SearchIsOptionalAndMovesNothingWhenDeclined)
{
    startGame();
    enter(players[0], "Test Pir, Rascal");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    aim(players[0], offer, players[0]);
    const int handA = count(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_GE(request.prompt().options_size(), 1);
    Command_PromptResponse reply;
    reply.set_prompt_id(request.prompt().prompt_id()); // no option picked: the search finds nothing
    ResponseContainer rc(0);
    GameEventStorage done;
    players[0]->cmdPromptResponse(reply, rc, done);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handA);
    EXPECT_FALSE(inZone(players[0], ZoneNames::HAND, QStringLiteral("Test Toothy, Friend")));
}

TEST_F(PartnerWithTutorTest, AutomationOffOffersNothing)
{
    startGame(false, false);
    enter(players[0], "Test Pir, Rascal");
    EXPECT_EQ(offerOn(players[0]), nullptr);
    EXPECT_FALSE(inZone(players[0], ZoneNames::HAND, QStringLiteral("Test Toothy, Friend")));
}

} // namespace
