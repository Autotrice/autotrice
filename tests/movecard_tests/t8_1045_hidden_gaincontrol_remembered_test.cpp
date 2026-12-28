/** @file t8_1045_hidden_gaincontrol_remembered_test.cpp
 *  @brief t8-1045: ChangeZone Hidden Exile to Battlefield with GainControl$ for a remembered card (Rona, Tolarian
 * Obliterator): t8-1045: ChangeZone Hidden Exile to Battlefield with GainControl$ for a remembered card (Rona, Tolarian
 * Obliterator) Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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
    {"land", "Name:Test Land\nManaCost:no cost\nTypes:Land\n"},
    {"burn", "Name:Test Burn\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1\n"},
    {"obliterator",
     "Name:Test Obliterator\nManaCost:2\nTypes:Creature Construct\nPT:4/4\n"
     "T:Mode$ DamageDone | ValidTarget$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | DefinedPlayer$ TriggeredSourceController | "
     "AtRandom$ True | RememberChanged$ True | SubAbility$ DBLand\n"
     "SVar:DBLand:DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ChangeType$ Land.IsRemembered | "
     "Hidden$ True | Optional$ True | GainControl$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Land", "Test Burn", "Test Obliterator"}) {
        for (int i = 0; i < 5; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T81045HiddenGaincontrolRememberedTest : public ::testing::Test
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

TEST(T81045Support, RememberedHiddenExileReturnUnderTheCastersControlIsSupported)
{
    const auto reasons = [](const char *line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    EXPECT_EQ(reasons("DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ChangeType$ Land.IsRemembered | "
                      "Hidden$ True | Optional$ True | GainControl$ True"),
              QStringList{});
    // Without a reference to the remembered cards the pick has no bounded pool: still manual.
    EXPECT_TRUE(reasons("DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ChangeType$ Land | "
                        "Hidden$ True | Optional$ True | GainControl$ True")
                    .contains(QStringLiteral("param:ChangeZone.GainControl")));
    // Only the battlefield can change controllers.
    EXPECT_TRUE(reasons("DB$ ChangeZone | Origin$ Exile | Destination$ Hand | ChangeType$ Land.IsRemembered | "
                        "Hidden$ True | Optional$ True | GainControl$ True")
                    .contains(QStringLiteral("param:ChangeZone.GainControl")));
}

// review-G4: the support check and the server's planChosen read the shape through this one helper.
TEST(T81045Support, RememberedGainControlPickShape)
{
    const auto pick = [](const char *line) {
        return rules::rememberedGainControlPick(rules::ScriptAbility::parse(line));
    };
    EXPECT_TRUE(pick("DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ChangeType$ Land.IsRemembered | "
                     "Hidden$ True | GainControl$ True"));
    EXPECT_TRUE(pick("DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | "
                     "ChangeType$ Land.IsRemembered,Creature.IsRemembered | Hidden$ True | GainControl$ True"));
    // One alternative not bounded by the remembered cards, or a negated one: not this pick.
    EXPECT_FALSE(pick("DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | "
                      "ChangeType$ Land.IsRemembered,Creature | Hidden$ True | GainControl$ True"));
    EXPECT_FALSE(pick("DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ChangeType$ Land.!IsRemembered | "
                      "Hidden$ True | GainControl$ True"));
    EXPECT_FALSE(pick("DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | GainControl$ True | Hidden$ True"));
    EXPECT_FALSE(pick("DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ChangeType$ Land.IsRemembered | "
                      "GainControl$ True"))
        << "not Hidden$";
    EXPECT_FALSE(pick("DB$ ChangeZone | Origin$ Exile | Destination$ Hand | ChangeType$ Land.IsRemembered | "
                      "Hidden$ True | GainControl$ True"));
    EXPECT_FALSE(pick("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Land.IsRemembered | "
                      "Hidden$ True | GainControl$ True"));
    EXPECT_FALSE(pick("DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ChangeType$ Land.IsRemembered | "
                      "Hidden$ True | GainControl$ True | DefinedPlayer$ You"));
    EXPECT_FALSE(pick("DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ChangeType$ Land.IsRemembered | "
                      "Hidden$ True | GainControl$ True | ChooseFromDefined$ Remembered"));
}

TEST_F(T81045HiddenGaincontrolRememberedTest, TheRememberedLandEntersUnderTheDamagedCardsControllersControl)
{
    startGame();
    Server_Card *rona = put(players[0], "Test Obliterator");
    ASSERT_NE(rona, nullptr);
    // Player B's hand: one land only, so the random exile is that land.
    for (Server_Card *card : zone(players[1], ZoneNames::HAND)->getCards()) {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::HAND), {&move},
                                       zone(players[1], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    Server_Card *land = put(players[1], "Test Land", ZoneNames::HAND);
    ASSERT_NE(land, nullptr);
    Server_Card *burn = put(players[1], "Test Burn", ZoneNames::STACK);
    ASSERT_NE(burn, nullptr);
    game->takeTriggerEvents();

    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[1]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(burn->getId());
    arrow.set_target_player_id(players[0]->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(rona->getId());
    ResponseContainer rc(0);
    GameEventStorage arrowGes;
    ASSERT_EQ(players[1]->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);
    GameEventStorage burnGes;
    ASSERT_EQ(resolve(players[1], burn, burnGes), Response::RespOk);
    ASSERT_EQ(rona->getDamage(), 1);

    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << noticeText(ges).toStdString();
    // The optional pick may ask; the test answers yes through the pending prompt when one is raised.
    const auto onTable = [&](Server_Player *who) {
        for (Server_Card *card : zone(who, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == QStringLiteral("Test Land")) {
                return card;
            }
        }
        return static_cast<Server_Card *>(nullptr);
    };
    // The "may" is asked of the ability's controller before anything moves.
    int promptId = -1;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) && promptId < 0 &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            promptId = event.GetExtension(Event_PromptRequest::ext).prompt().prompt_id();
        }
    }
    ASSERT_GE(promptId, 0);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 1) << "nothing moves before the answer";
    Command_PromptResponse reply;
    reply.set_prompt_id(promptId);
    reply.add_option(0); // Yes
    ResponseContainer answerRc(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(reply, answerRc, done), Response::RespOk);
    // Then the caster picks among the remembered cards: the exiled land, found in the other player's exile.
    int pickId = -1;
    for (const auto *item : done.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) && pickId < 0 &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            const Event_PromptRequest &request = event.GetExtension(Event_PromptRequest::ext);
            pickId = request.prompt().prompt_id();
            ASSERT_EQ(request.prompt().options_size(), 1);
            EXPECT_EQ(request.prompt().options(0).player_id(), players[1]->getPlayerId());
        }
    }
    ASSERT_GE(pickId, 0);
    Command_PromptResponse pick;
    pick.set_prompt_id(pickId);
    pick.add_option(0);
    GameEventStorage picked;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, answerRc, picked), Response::RespOk);
    ASSERT_NE(onTable(players[0]), nullptr) << "the land enters under Rona's controller";
    EXPECT_EQ(onTable(players[1]), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(onTable(players[0]), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 1) << "the land is back in the hand";
}

} // namespace
