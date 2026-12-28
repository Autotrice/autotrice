/** @file train_t8_533_champion_test.cpp
 *  @brief K:Champion expands into an enters trigger (exile another creature of the type you control, or sacrifice
 *         this) and a leaves trigger that returns the exiled card (KW-CHAMPION). Made-up scripts in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/zone_names.h>

// The server code's RNG entry point. Grouped movecard tests share movecard_rng.cpp; a standard test defines it here.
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                notices.append(notice.notice_type());
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    refusalReasons.append(QString::fromStdString(notice.reason()));
                }
            }
        }
    }
    QList<int> notices;
    QStringList refusalReasons;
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
    {"hero", "Name:Test Changeling Hero\nManaCost:1\nTypes:Creature Shapeshifter\nPT:4/4\nK:Champion:Kithkin\n"},
    {"any", "Name:Test Any Champion\nManaCost:1\nTypes:Creature Shapeshifter\nPT:4/4\nK:Champion:Creature\n"},
    {"two", "Name:Test Two Type Champion\nManaCost:1\nTypes:Creature Shapeshifter\nPT:4/4\nK:Champion:Kithkin,Elf\n"},
    {"kithkin", "Name:Test Kithkin\nManaCost:1\nTypes:Creature Kithkin\nPT:1/1\n"},
    {"elf", "Name:Test Elf\nManaCost:1\nTypes:Creature Elf\nPT:1/1\n"},
    {"goblin", "Name:Test Goblin\nManaCost:1\nTypes:Creature Goblin\nPT:1/1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Changeling Hero", "Test Any Champion", "Test Two Type Champion", "Test Kithkin",
                             "Test Elf", "Test Goblin"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChampionTest : public ::testing::Test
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

    /// Moves @p card to @p toZone with a client's Command_MoveCard, as the server sees a played card.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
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
    Server_Card *put(Server_Player *player, const QString &name)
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
                    cardMove.set_card_id(i); // hidden zones address a card by position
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
        return move(player, inHand, ZoneNames::TABLE);
    }

    /// Makes a 1/1 Kithkin creature token for @p player and returns it.
    Server_Card *createKithkinToken(Server_Player *player)
    {
        const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
        GameCommand command;
        auto *create = command.MutableExtension(Command_CreateToken::ext);
        create->set_zone(ZoneNames::TABLE);
        create->set_card_name("Test Kithkin");
        create->set_types("Creature Kithkin");
        create->set_pt("1/1");
        create->set_destroy_on_zone_change(true);
        create->set_count(1);
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (!before.contains(card)) {
                return card;
            }
        }
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode activateCmd(Server_Player *player, Server_Card *card, int abilityIndex)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_ability_index(abilityIndex);
        cmd->set_pay_cost(true);
        return send(player, command);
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

    Response::ResponseCode phaseCmd(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        return send(player, command);
    }

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    /// Passes the turn round the table back to player 0 and moves to their upkeep. Each pass halts at the next
    /// upkeep where a phase trigger is due (even another player's, where ValidPlayer$ You offers nothing), so three
    /// passes from a just-resolved upkeep land on player 0's next one.
    void toNextUpkeepOfPlayerZero()
    {
        for (int i = 0; i < 3; ++i) {
            ASSERT_EQ(nextTurnCmd(players[game->getActivePlayer()]), Response::RespOk);
        }
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
        ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    }

    static int countersOf(const Server_Card *card, const char *type)
    {
        const int id = card ? card->counterIdForType(QString::fromLatin1(type)) : -1;
        return id >= 0 ? card->getCounter(id) : 0;
    }

    void undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    static bool inZone(Server_Player *player, const char *zoneName, const Server_Card *card)
    {
        return zone(player, zoneName)->getCards().contains(const_cast<Server_Card *>(card));
    }

    static Server_Card *find(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *c : zone(player, zoneName)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    /// Resolves the one offered trigger whose source is @p card (the upkeep trigger or its sacrifice).
    Response::ResponseCode resolveOfferOf(Server_Player *player, const Server_Card *card, bool decline = false)
    {
        for (Server_Card *offer : offers(player)) {
            if (!card || offer->getOfferedTriggerSource() == card) {
                const Response::ResponseCode code = resolveCmd(player, offer);
                answerPrompts(player, decline);
                return code;
            }
        }
        ADD_FAILURE() << "no offer from the card";
        return Response::RespContextError;
    }

    /// Answers every question the resolution asks with its first option (yes, then the first candidate), or declines
    /// the first when @p decline.
    void answerPrompts(Server_Player *player, bool decline = false)
    {
        for (int guard = 0; game->getPendingResolve() && guard < 10; ++guard) {
            Command_PromptResponse cmd;
            cmd.set_prompt_id(game->getPendingResolve()->promptId);
            if (guard == 0 && decline) {
                cmd.add_option(1); // "No" to the optional exile
            } else {
                cmd.add_option(0);
            }
            ResponseContainer response(0);
            GameEventStorage ges;
            const auto code = player->cmdPromptResponse(cmd, response, ges);
            EXPECT_EQ(code, Response::RespOk);
            ges.sendToGame(game);
        }
    }

    /// Answers prompts until a refusal ends the resolve (a refused plan returns RespContextError from the answer).
    void answerPromptsUntilRefusal(Server_Player *player)
    {
        for (int guard = 0; game->getPendingResolve() && guard < 10; ++guard) {
            Command_PromptResponse cmd;
            cmd.set_prompt_id(game->getPendingResolve()->promptId);
            cmd.add_option(0);
            ResponseContainer response(0);
            GameEventStorage ges;
            const auto code = player->cmdPromptResponse(cmd, response, ges);
            ges.sendToGame(game);
            if (code != Response::RespOk) {
                break;
            }
        }
    }
};

} // namespace

TEST(ChampionParse, ExpandsToTheEntersAndLeavesTriggersAndPassesTheSupportCheck)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:X\nTypes:Creature Shapeshifter\nPT:1/1\nK:Champion:Kithkin,Elf\n"));
    ASSERT_EQ(script.faces.size(), 1);
    const rules::CardFace &face = script.faces[0];
    ASSERT_EQ(face.triggers.size(), 2);
    const rules::ScriptAbility exile =
        rules::ScriptAbility::parse(face.svars.value(face.triggers[0].param(QStringLiteral("Execute"))));
    EXPECT_EQ(exile.param(QStringLiteral("ChangeType")),
              QStringLiteral("Permanent.Kithkin+Other+YouCtrl,Permanent.Elf+Other+YouCtrl"));
    const rules::FaceSupport support = rules::checkSupport(face);
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_TRUE(support.keywordLines[0].parsed) << support.keywordLines[0].reasons.join(",").toStdString();
    for (const rules::AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.reasons.isEmpty())
            << ability.source.toStdString() << ": " << ability.reasons.join(",").toStdString();
    }
}

TEST(ChampionParse, AnOddTypeIsNotExpandedAndStaysManual)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:X\nTypes:Creature\nPT:1/1\nK:Champion:Elf+Other\n"));
    EXPECT_TRUE(script.faces[0].triggers.isEmpty());
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_FALSE(support.keywordLines[0].parsed);
}

TEST_F(ChampionTest, ExilesAnotherCreatureOfTheTypeAndReturnsItWhenTheChampionLeaves)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *kithkin = put(p, QStringLiteral("Test Kithkin"));
    Server_Card *goblin = put(p, QStringLiteral("Test Goblin"));
    ASSERT_NE(kithkin, nullptr);
    ASSERT_NE(goblin, nullptr);
    Server_Card *hero = put(p, QStringLiteral("Test Changeling Hero"));
    ASSERT_NE(hero, nullptr);
    ASSERT_EQ(offers(p).size(), 1);
    ASSERT_EQ(resolveOfferOf(p, hero), Response::RespOk);
    EXPECT_TRUE(inZone(p, ZoneNames::TABLE, hero)) << "the champion stays";
    EXPECT_TRUE(inZone(p, ZoneNames::TABLE, goblin)) << "a goblin is not a Kithkin";
    EXPECT_FALSE(inZone(p, ZoneNames::TABLE, kithkin));
    EXPECT_TRUE(find(p, ZoneNames::EXILE, QStringLiteral("Test Kithkin")));

    // The champion leaves: the exiled card returns.
    move(p, hero, ZoneNames::GRAVE);
    ASSERT_FALSE(offers(p).isEmpty());
    ASSERT_EQ(resolveOfferOf(p, nullptr), Response::RespOk);
    EXPECT_TRUE(find(p, ZoneNames::TABLE, QStringLiteral("Test Kithkin"))) << "the champion's exiled card returned";
    EXPECT_FALSE(find(p, ZoneNames::EXILE, QStringLiteral("Test Kithkin")));

    undoResolve(p);
    EXPECT_FALSE(find(p, ZoneNames::TABLE, QStringLiteral("Test Kithkin"))) << "undo puts it back in exile";
    EXPECT_TRUE(find(p, ZoneNames::EXILE, QStringLiteral("Test Kithkin")));
}

TEST_F(ChampionTest, DecliningTheExileSacrificesTheChampionAndKeepsTheOtherCreature)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *kithkin = put(p, QStringLiteral("Test Kithkin"));
    Server_Card *hero = put(p, QStringLiteral("Test Changeling Hero"));
    ASSERT_NE(hero, nullptr);
    ASSERT_EQ(resolveOfferOf(p, hero, true), Response::RespOk);
    EXPECT_FALSE(find(p, ZoneNames::TABLE, QStringLiteral("Test Changeling Hero"))) << "declined: sacrificed";
    EXPECT_TRUE(find(p, ZoneNames::GRAVE, QStringLiteral("Test Changeling Hero")));
    EXPECT_TRUE(inZone(p, ZoneNames::TABLE, kithkin));
    // Its leave trigger has no exiled card to return: resolving it does nothing and does not wedge the game.
    for (Server_Card *offer : offers(p)) {
        EXPECT_EQ(resolveCmd(p, offer), Response::RespOk);
    }
    answerPrompts(p);
    EXPECT_FALSE(game->getPendingResolve());
    EXPECT_TRUE(inZone(p, ZoneNames::TABLE, kithkin));
}

TEST_F(ChampionTest, NothingToExileSacrificesTheChampion)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *goblin = put(p, QStringLiteral("Test Goblin"));
    Server_Card *hero = put(p, QStringLiteral("Test Changeling Hero"));
    ASSERT_NE(hero, nullptr);
    resolveOfferOf(p, hero, true);
    EXPECT_FALSE(find(p, ZoneNames::TABLE, QStringLiteral("Test Changeling Hero")));
    EXPECT_TRUE(find(p, ZoneNames::GRAVE, QStringLiteral("Test Changeling Hero")));
    EXPECT_TRUE(inZone(p, ZoneNames::TABLE, goblin));
}

TEST_F(ChampionTest, CreatureFormExilesAnyOtherCreatureYouControl)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *goblin = put(p, QStringLiteral("Test Goblin"));
    Server_Card *champ = put(p, QStringLiteral("Test Any Champion"));
    ASSERT_NE(champ, nullptr);
    ASSERT_EQ(resolveOfferOf(p, champ), Response::RespOk);
    EXPECT_TRUE(inZone(p, ZoneNames::TABLE, champ));
    EXPECT_FALSE(inZone(p, ZoneNames::TABLE, goblin));
    EXPECT_TRUE(find(p, ZoneNames::EXILE, QStringLiteral("Test Goblin")));
}

TEST_F(ChampionTest, TwoTypeFormAcceptsEitherType)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *elf = put(p, QStringLiteral("Test Elf"));
    Server_Card *champ = put(p, QStringLiteral("Test Two Type Champion"));
    ASSERT_NE(champ, nullptr);
    ASSERT_EQ(resolveOfferOf(p, champ), Response::RespOk);
    EXPECT_TRUE(inZone(p, ZoneNames::TABLE, champ));
    EXPECT_FALSE(inZone(p, ZoneNames::TABLE, elf));
    EXPECT_TRUE(find(p, ZoneNames::EXILE, QStringLiteral("Test Elf")));
}

TEST_F(ChampionTest, ExilesAndChampionsAToken)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *token = createKithkinToken(p);
    ASSERT_NE(token, nullptr);
    ASSERT_TRUE(token->getDestroyOnZoneChange());
    Server_Card *hero = put(p, QStringLiteral("Test Changeling Hero"));
    ASSERT_NE(hero, nullptr);
    ASSERT_EQ(offers(p).size(), 1);
    ASSERT_EQ(resolveOfferOf(p, hero), Response::RespOk);
    EXPECT_TRUE(uis[0]->refusalReasons.isEmpty()) << uis[0]->refusalReasons.join(QStringLiteral("; ")).toStdString();
    EXPECT_TRUE(inZone(p, ZoneNames::TABLE, hero)) << "the champion stays";
    EXPECT_FALSE(inZone(p, ZoneNames::TABLE, token)) << "the token was exiled";
    EXPECT_FALSE(inZone(p, ZoneNames::EXILE, token)) << "a token ceases to exist in exile (CR 111.7)";
    EXPECT_TRUE(find(p, ZoneNames::EXILE, QStringLiteral("Test Kithkin")) == nullptr);

    // The champion leaves: the exiled-with record has no token to return, and the leaves trigger resolves cleanly.
    move(p, hero, ZoneNames::GRAVE);
    ASSERT_FALSE(offers(p).isEmpty());
    ASSERT_EQ(resolveOfferOf(p, nullptr), Response::RespOk);
    EXPECT_TRUE(uis[0]->refusalReasons.isEmpty()) << uis[0]->refusalReasons.join(QStringLiteral("; ")).toStdString();
    EXPECT_FALSE(game->getPendingResolve());
    EXPECT_FALSE(find(p, ZoneNames::TABLE, QStringLiteral("Test Kithkin"))) << "nothing comes back";
    EXPECT_FALSE(find(p, ZoneNames::EXILE, QStringLiteral("Test Kithkin")));
    EXPECT_TRUE(find(p, ZoneNames::GRAVE, QStringLiteral("Test Changeling Hero")));
}

TEST_F(ChampionTest, RealCopyCanBeChampioned)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *kithkin = put(p, QStringLiteral("Test Kithkin"));
    ASSERT_NE(kithkin, nullptr);
    kithkin->setCopyOf(QStringLiteral("Test Kithkin"));
    Server_Card *hero = put(p, QStringLiteral("Test Changeling Hero"));
    ASSERT_NE(hero, nullptr);
    ASSERT_EQ(offers(p).size(), 1);
    ASSERT_EQ(resolveOfferOf(p, hero), Response::RespOk);
    EXPECT_TRUE(uis[0]->refusalReasons.isEmpty()) << uis[0]->refusalReasons.join(QStringLiteral("; ")).toStdString();
    EXPECT_TRUE(inZone(p, ZoneNames::TABLE, hero)) << "the champion stays";
    EXPECT_FALSE(inZone(p, ZoneNames::TABLE, kithkin));
    EXPECT_TRUE(inZone(p, ZoneNames::EXILE, kithkin)) << "the copy moved to exile";

    move(p, hero, ZoneNames::GRAVE);
    ASSERT_FALSE(offers(p).isEmpty());
    ASSERT_EQ(resolveOfferOf(p, nullptr), Response::RespOk);
    EXPECT_TRUE(uis[0]->refusalReasons.isEmpty()) << uis[0]->refusalReasons.join(QStringLiteral("; ")).toStdString();
    EXPECT_TRUE(inZone(p, ZoneNames::TABLE, kithkin)) << "the copy returned";
}

TEST_F(ChampionTest, UndoOfChampioningATokenRestoresTokenAndDropsEmptyRecord)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *token = createKithkinToken(p);
    ASSERT_NE(token, nullptr);
    Server_Card *hero = put(p, QStringLiteral("Test Changeling Hero"));
    ASSERT_NE(hero, nullptr);
    ASSERT_EQ(offers(p).size(), 1);
    ASSERT_EQ(resolveOfferOf(p, hero), Response::RespOk);
    EXPECT_TRUE(uis[0]->refusalReasons.isEmpty()) << uis[0]->refusalReasons.join(QStringLiteral("; ")).toStdString();
    EXPECT_FALSE(inZone(p, ZoneNames::TABLE, token));
    auto emptyExiledWithRecords = [&]() {
        int count = 0;
        for (const EffectStatic &entry : game->getEffectStatics()) {
            count += entry.exiledWith && entry.remembered.isEmpty() ? 1 : 0;
        }
        return count;
    };
    EXPECT_EQ(emptyExiledWithRecords(), 1);

    undoResolve(p);
    EXPECT_NE(find(p, ZoneNames::TABLE, QStringLiteral("Test Kithkin")), nullptr) << "the token came back";
    EXPECT_EQ(emptyExiledWithRecords(), 0) << "the champion's empty record is gone";
    EXPECT_TRUE(inZone(p, ZoneNames::TABLE, hero));
    EXPECT_TRUE(uis[0]->refusalReasons.isEmpty()) << uis[0]->refusalReasons.join(QStringLiteral("; ")).toStdString();
}

TEST_F(ChampionTest, FaceDownPermanentIsStillRefused)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *kithkin = put(p, QStringLiteral("Test Kithkin"));
    ASSERT_NE(kithkin, nullptr);
    kithkin->setFaceDown(true);
    Server_Card *champ = put(p, QStringLiteral("Test Any Champion"));
    ASSERT_NE(champ, nullptr);
    ASSERT_EQ(offers(p).size(), 1);
    ASSERT_EQ(resolveCmd(p, offers(p).first()), Response::RespOk);
    answerPromptsUntilRefusal(p);
    ASSERT_FALSE(uis[0]->refusalReasons.isEmpty());
    EXPECT_TRUE(uis[0]->refusalReasons.join(QStringLiteral("; ")).contains(QStringLiteral("copy or face-down")))
        << uis[0]->refusalReasons.join(QStringLiteral("; ")).toStdString();
    EXPECT_TRUE(inZone(p, ZoneNames::TABLE, kithkin)) << "refusal changes nothing";
    EXPECT_TRUE(inZone(p, ZoneNames::TABLE, champ));
}
