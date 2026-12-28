/** @file t8_473_mass_effects_read_the_chosen_type_or_test.cpp
 *  @brief CHOOSE-TYPE-SPELLS for the mass effects: DamageAll reads the chosen colour, TapOrUntapAll and a mass
 *         GainControl read the chosen type, and a choice that must outlive the spell stays manual.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library (this test builds standalone)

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
    // Sudden Demise: choose a colour, then damage every creature of it.
    {"demise", "Name:Test Demise\nManaCost:2 R\nTypes:Sorcery\n"
               "A:SP$ ChooseColor | Defined$ You | SubAbility$ DBDamage\n"
               "SVar:DBDamage:DB$ DamageAll | NumDmg$ 3 | ValidCards$ Creature.ChosenColor\n"},
    {"redbear", "Name:Test Red Bear\nManaCost:1 R\nColors:red\nTypes:Creature Bear\nPT:2/2\n"},
    {"greenbear", "Name:Test Green Bear\nManaCost:1 G\nColors:green\nTypes:Creature Bear\nPT:2/2\n"},
    // Turnabout: choose a card type, then tap or untap every permanent of it target player controls.
    {"turnabout", "Name:Test Turnabout\nManaCost:2 U\nTypes:Instant\n"
                  "A:SP$ ChooseType | Type$ Card | ValidTypes$ Artifact,Creature,Land | SubAbility$ DBTapOrUntap\n"
                  "SVar:DBTapOrUntap:DB$ TapOrUntapAll | ValidTgts$ Player | ValidCards$ Card.ChosenType\n"},
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    {"beast", "Name:Test Beast\nManaCost:1 G\nTypes:Creature Beast\nPT:2/2\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
    // Peer Pressure: choose a creature type; take them all only when you control more than every other player.
    {"pressure", "Name:Test Pressure\nManaCost:2 U\nTypes:Sorcery\n"
                 "A:SP$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBGain\n"
                 "SVar:DBGain:DB$ GainControl | AllValid$ Creature.ChosenType | NewController$ You | "
                 "ConditionCheckSVar$ Mine | ConditionSVarCompare$ GTY\n"
                 "SVar:Mine:Count$Valid Creature.ChosenType+YouCtrl\n"
                 "SVar:Y:PlayerCountOther$HighestValid Creature.ChosenType+YouCtrl\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    // Prismatic Strands: the choice outlives the spell; the Effect keeps it (504).
    {"strands", "Name:Test Strands\nManaCost:1 W\nTypes:Instant\n"
                "A:SP$ ChooseColor | Defined$ You | SubAbility$ DBEffect\n"
                "SVar:DBEffect:DB$ Effect | ReplacementEffects$ RPrevent\n"
                "SVar:RPrevent:Event$ DamageDone | Prevent$ True | ActiveZones$ Command | "
                "ValidSource$ Card.ChosenColor | Description$ Prevent all damage a source of the chosen colour "
                "would deal this turn.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Demise", "Test Red Bear", "Test Green Bear", "Test Turnabout", "Test Relic",
                             "Test Beast", "Test Meadow", "Test Pressure", "Test Elf", "Test Strands"}) {
        for (int i = 0; i < 8; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class MassChoiceEffectsTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p zone and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                const QList<Server_Card *> before = to->getCards();
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
                ADD_FAILURE() << "no new " << name.toStdString();
                return nullptr;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    /// Whether @p card is on @p player's battlefield.
    static bool controls(Server_Player *player, Server_Card *card)
    {
        return player->getZones().value(ZoneNames::TABLE)->getCards().contains(card);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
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

    /// Aim the spell on the stack at @p target player.
    static void aimAtPlayer(Server_Player *caster, Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        cmd.set_target_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    /// Answers the open prompt with the option keyed @p key.
    void answer(const QString &key, GameEventStorage &ges)
    {
        ASSERT_NE(pendingId(), 0u) << key.toStdString();
        const int option = pendingOptionIndex(game, key);
        ASSERT_GE(option, 0) << key.toStdString();
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(static_cast<unsigned>(option));
        ResponseContainer rc(0);
        ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    /// Resolves @p spell and answers its prompts with @p keys, in order.
    void resolveChoosing(Server_Card *spell, const QStringList &keys)
    {
        GameEventStorage asked;
        ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk) << refusalOf(asked).toStdString();
        for (const QString &key : keys) {
            GameEventStorage ges;
            answer(key, ges);
        }
        ASSERT_EQ(pendingId(), 0u);
    }
};

TEST_F(MassChoiceEffectsTest, TheMassEffectsLeaveTheSpellReaderReasonBehind)
{
    const auto reasons = [this](const char *name) {
        const auto card = server.library.find(name);
        return card.script ? rules::checkSupport(card.script->faces.first()).abilities.first().reasons : QStringList{};
    };
    EXPECT_TRUE(reasons("Test Demise").isEmpty()) << reasons("Test Demise").join(',').toStdString();
    EXPECT_TRUE(reasons("Test Turnabout").isEmpty()) << reasons("Test Turnabout").join(',').toStdString();
    EXPECT_TRUE(reasons("Test Pressure").isEmpty()) << reasons("Test Pressure").join(',').toStdString();
    // The choice outlives the spell: an Effect keeps it for the lines it hosts (504).
    EXPECT_TRUE(reasons("Test Strands").isEmpty()) << reasons("Test Strands").join(',').toStdString();
}

TEST_F(MassChoiceEffectsTest, DamageAllDamagesOnlyTheChosenColourAndUndoes)
{
    startGame();
    put(players[0], "Test Red Bear", ZoneNames::TABLE);
    put(players[1], "Test Red Bear", ZoneNames::TABLE);
    put(players[2], "Test Green Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Demise", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, {QStringLiteral("Red")}));
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Red Bear"), 1) << "every player's red creature is damaged";
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Red Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Green Bear"), 1) << "a green creature is untouched";
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE, "Test Green Bear"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Red Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Red Bear"), 1);
}

TEST_F(MassChoiceEffectsTest, TapOrUntapAllReadsTheChosenTypeForEveryCardTypeAndBothAnswers)
{
    startGame();
    Server_Card *artifact = put(players[1], "Test Relic", ZoneNames::TABLE);
    Server_Card *creature = put(players[1], "Test Beast", ZoneNames::TABLE);
    Server_Card *land = put(players[1], "Test Meadow", ZoneNames::TABLE);
    ASSERT_TRUE(artifact && creature && land);

    // Tap the artifact: the creature and the land are not the chosen type.
    Server_Card *spell = put(players[0], "Test Turnabout", ZoneNames::STACK);
    aimAtPlayer(players[0], spell, players[1]);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, {QStringLiteral("Artifact"), QStringLiteral("tap")}));
    EXPECT_TRUE(artifact->getTapped());
    EXPECT_FALSE(creature->getTapped());
    EXPECT_FALSE(land->getTapped());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(artifact->getTapped()) << "the tap undoes";

    // Untap the creature.
    creature->setTapped(true);
    spell = put(players[0], "Test Turnabout", ZoneNames::STACK);
    aimAtPlayer(players[0], spell, players[1]);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, {QStringLiteral("Creature"), QStringLiteral("untap")}));
    EXPECT_FALSE(creature->getTapped());
    EXPECT_FALSE(artifact->getTapped());
    EXPECT_FALSE(land->getTapped());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(creature->getTapped()) << "the untap undoes";

    // Tap the land.
    spell = put(players[0], "Test Turnabout", ZoneNames::STACK);
    aimAtPlayer(players[0], spell, players[1]);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, {QStringLiteral("Land"), QStringLiteral("tap")}));
    EXPECT_TRUE(land->getTapped());
    EXPECT_TRUE(creature->getTapped());
    EXPECT_FALSE(artifact->getTapped());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(land->getTapped());
}

TEST_F(MassChoiceEffectsTest, AGainControlMassReadsTheChosenTypeWhenYouLeadEveryOtherPlayer)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Elf", ZoneNames::TABLE);
    put(players[0], "Test Elf", ZoneNames::TABLE);
    Server_Card *second = put(players[1], "Test Elf", ZoneNames::TABLE);
    Server_Card *third = put(players[2], "Test Elf", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Pressure", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, {QStringLiteral("Elf")}));
    EXPECT_TRUE(controls(players[0], mine));
    EXPECT_TRUE(controls(players[0], second)) << "the second player's Elf is taken";
    EXPECT_TRUE(controls(players[0], third)) << "the third player's Elf is taken";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(controls(players[0], mine));
    EXPECT_TRUE(controls(players[1], second));
    EXPECT_TRUE(controls(players[2], third));
}

TEST_F(MassChoiceEffectsTest, AGainControlMassDoesNothingOnATie)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Elf", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Elf", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Pressure", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, {QStringLiteral("Elf")}));
    EXPECT_TRUE(controls(players[0], mine));
    EXPECT_TRUE(controls(players[1], theirs)) << "one each: a tie does nothing";
}

TEST_F(MassChoiceEffectsTest, AGainControlMassDoesNothingWhenAThirdPlayerLeads)
{
    startGame();
    put(players[0], "Test Elf", ZoneNames::TABLE);
    put(players[0], "Test Elf", ZoneNames::TABLE);
    put(players[1], "Test Elf", ZoneNames::TABLE);
    Server_Card *third1 = put(players[2], "Test Elf", ZoneNames::TABLE);
    Server_Card *third2 = put(players[2], "Test Elf", ZoneNames::TABLE);
    put(players[2], "Test Elf", ZoneNames::TABLE); // the third player has three: more than the caster's two
    Server_Card *spell = put(players[0], "Test Pressure", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, {QStringLiteral("Elf")}));
    EXPECT_TRUE(controls(players[2], third1));
    EXPECT_TRUE(controls(players[2], third2)) << "the third player is compared too, not only the second";
}

TEST_F(MassChoiceEffectsTest, AChoiceThatMustOutliveTheSpellIsKeptByTheEffect)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Strands", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, {QStringLiteral("Red")}));
    const QList<EffectStatic> effects = game->getEffectStatics();
    ASSERT_FALSE(effects.isEmpty()) << "the Effect outlives the spell";
    EXPECT_EQ(effects.first().chosenColor, QStringLiteral("Red")) << "it kept the spell's choice";
}

} // namespace
