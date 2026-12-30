// Chira, All In: the coin and dice batches parse; the Discarded/Targeted Random$ triggers stay refused (no
// random-discard or random-target event is tracked). Mode$ FacesDilemma | Random$ True fires only for a mode chosen
// at random (GenericChoice AtRandom$ True, Charm Random$ True), checked here through the server.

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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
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
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

using namespace rules;

namespace
{
TriggerSpec specOf(const char *params)
{
    return TriggerSpec::parse(ScriptAbility::parse(QString::fromLatin1(params)));
}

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
    {"randchoice", "Name:Test Rand Choice\nManaCost:B\nTypes:Sorcery\n"
                   "A:SP$ GenericChoice | AtRandom$ True | Choices$ DBGain,DBDrain\n"
                   "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
                   "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
    {"plainchoice", "Name:Test Plain Choice\nManaCost:B\nTypes:Sorcery\n"
                    "A:SP$ GenericChoice | Choices$ DBGain,DBDrain\n"
                    "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
                    "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
    {"randcharm", "Name:Test Rand Charm\nManaCost:B\nTypes:Sorcery\n"
                  "A:SP$ Charm | Random$ True | Choices$ DBGain,DBDrain\n"
                  "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
                  "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
    {"plaincharm", "Name:Test Plain Charm\nManaCost:B\nTypes:Sorcery\n"
                   "A:SP$ Charm | Choices$ DBGain,DBDrain\n"
                   "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
                   "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
    {"twochoices", "Name:Test Two Choices\nManaCost:B\nTypes:Sorcery\n"
                   "A:SP$ GenericChoice | Choices$ DBA,DBB | SubAbility$ DBRand\n"
                   "SVar:DBA:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"
                   "SVar:DBB:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"
                   "SVar:DBRand:DB$ GenericChoice | AtRandom$ True | Choices$ DBA,DBB\n"},
    {"randwatch", "Name:Test Rand Watch\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ FacesDilemma | ValidPlayer$ You | Random$ True | Execute$ TrigLife | "
                  "TriggerZones$ Battlefield\n"
                  "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Rand Choice", "Test Plain Choice", "Test Rand Charm", "Test Plain Charm",
                             "Test Two Choices", "Test Rand Watch"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChiraRandomGameTest : public ::testing::Test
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

    unsigned resolveForPrompt(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        unsigned promptId = 0;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                promptId = event.GetExtension(Event_PromptRequest::ext).prompt().prompt_id();
            }
        }
        ges.sendToGame(game);
        return promptId;
    }

    Response::ResponseCode answerPrompt(Server_Player *player, unsigned promptId, unsigned option)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(promptId);
        cmd->add_option(option);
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
};

} // namespace

TEST_F(ChiraRandomGameTest, RandomChoiceFiresRandomWatch)
{
    startGame();
    place(players[0], "Test Rand Watch", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Rand Choice", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(resolveForPrompt(players[0], spell), 0u) << "the server picks, nothing is asked";
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(ChiraRandomGameTest, CharmRandomFiresRandomWatch)
{
    startGame();
    place(players[0], "Test Rand Watch", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Rand Charm", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(resolveForPrompt(players[0], spell), 0u);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(ChiraRandomGameTest, ChosenModesDoNotFireRandomWatch)
{
    startGame();
    place(players[0], "Test Rand Watch", ZoneNames::TABLE);
    Server_Card *choice = place(players[0], "Test Plain Choice", ZoneNames::STACK);
    ASSERT_NE(choice, nullptr);
    const unsigned choiceId = resolveForPrompt(players[0], choice);
    ASSERT_NE(choiceId, 0u);
    ASSERT_EQ(answerPrompt(players[0], choiceId, 1), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 0);
    Server_Card *charm = place(players[0], "Test Plain Charm", ZoneNames::STACK);
    ASSERT_NE(charm, nullptr);
    const unsigned charmId = resolveForPrompt(players[0], charm);
    ASSERT_NE(charmId, 0u);
    ASSERT_EQ(answerPrompt(players[0], charmId, 1), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 0);
}

// A dilemma faced by choice, then another at random, in one resolution: the random one still counts.
TEST_F(ChiraRandomGameTest, RandomDilemmaAfterAChosenOneStillFires)
{
    startGame();
    place(players[0], "Test Rand Watch", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Two Choices", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const unsigned promptId = resolveForPrompt(players[0], spell);
    ASSERT_NE(promptId, 0u);
    ASSERT_EQ(answerPrompt(players[0], promptId, 1), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST(ChiraRandomTriggers, DiscardedAllRandom)
{
    const TriggerSpec s = specOf("Mode$ DiscardedAll | TriggerZones$ Battlefield | ValidPlayer$ You | Random$ True | "
                                 "Execute$ X");
    EXPECT_FALSE(s.supported());
    EXPECT_TRUE(s.unsupported.join(",").contains(QStringLiteral("Random"))) << s.unsupported.join(",").toStdString();
}

TEST(ChiraRandomTriggers, BecomesTargetOnceRandom)
{
    const TriggerSpec s = specOf("Mode$ BecomesTargetOnce | TriggerZones$ Battlefield | ValidCause$ Card.YouCtrl | "
                                 "Random$ True | Execute$ X | Secondary$ True");
    EXPECT_FALSE(s.supported());
    EXPECT_TRUE(s.unsupported.join(",").contains(QStringLiteral("Random"))) << s.unsupported.join(",").toStdString();
}

TEST(ChiraRandomTriggers, FacesDilemmaRandomOnlyFiresOnARandomChoice)
{
    const TriggerSpec s = specOf("Mode$ FacesDilemma | TriggerZones$ Battlefield | ValidPlayer$ You | Random$ True | "
                                 "Execute$ X | Secondary$ True");
    ASSERT_TRUE(s.supported()) << s.unsupported.join(",").toStdString();
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(s.event);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.subjectIsController = true;
    context.randomChoice = false;
    EXPECT_FALSE(rule->matches(s, context));
    context.randomChoice = true;
    EXPECT_TRUE(rule->matches(s, context));
    // Without Random$ every dilemma counts, random or not.
    const TriggerSpec any = specOf("Mode$ FacesDilemma | ValidPlayer$ You | Execute$ X");
    context.randomChoice = false;
    EXPECT_TRUE(rule->matches(any, context));
}

TEST(ChiraRandomTriggers, CoinAndDiceOnce)
{
    const TriggerSpec c = specOf("Mode$ FlippedCoinOnce | TriggerZones$ Battlefield | ValidPlayer$ You | Execute$ X | "
                                 "Secondary$ True");
    EXPECT_TRUE(c.supported()) << c.unsupported.join(",").toStdString();
    const TriggerSpec d = specOf("Mode$ RolledDieOnce | TriggerZones$ Battlefield | ValidPlayer$ You | Execute$ X | "
                                 "Secondary$ True");
    EXPECT_TRUE(d.supported()) << d.unsupported.join(",").toStdString();
}
