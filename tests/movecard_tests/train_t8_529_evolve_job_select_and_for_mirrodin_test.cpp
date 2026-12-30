/** @file t8_529_evolve_job_select_and_for_mirrodin_test.cpp
 *  @brief KW-EVOLVE / KW-JOB-SELECT / KW-FOR-MIRRODIN: the keyword expansions and what the server plays of them.
 *         Evolve is an enters trigger gated on `Condition$ Evolve` (the entering creature against the source);
 *         Job select and For Mirrodin are the Living-Weapon shape (make a token, attach the Equipment to it) with
 *         their own token script and SVars. Scripts are inline; Forge token shapes.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

using namespace rules;

// The RNG hook is the engine's global one (libcockatrice_rng): RNG_Abstract *rng = nullptr; is pointed at the
// fixed LowestRng below in each fixture's SetUp.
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
    {"evolve", "Name:Test Evolve\nManaCost:1 G\nTypes:Creature Beast\nPT:2/2\nK:Evolve\n"},
    {"big", "Name:Test Big\nManaCost:2 G\nTypes:Creature Bear\nPT:4/4\n"},
    {"small", "Name:Test Small\nManaCost:G\nTypes:Creature Mouse\nPT:1/1\n"},
    {"flat", "Name:Test Flat\nManaCost:1 G\nTypes:Creature Ape\nPT:2/2\n"},
    {"spiky", "Name:Test Spiky\nManaCost:1 R\nTypes:Creature Goblin\nPT:3/1\n"},
    {"wall", "Name:Test Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:1/3\n"},
    {"jobselect", "Name:Test Job Select\nManaCost:2\nTypes:Artifact Equipment\nK:Job select\nK:Equip:1\n"},
    {"formirrodin", "Name:Test For Mirrodin\nManaCost:2\nTypes:Artifact Equipment\nK:For Mirrodin\nK:Equip:1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Evolve", "Test Big", "Test Small", "Test Flat", "Test Spiky", "Test Wall",
                             "Test Job Select", "Test For Mirrodin"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Small", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_529EvolveJobSelectTest : public ::testing::Test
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
        server.library.addTokenScript("c_1_1_hero", "Name:Hero\nManaCost:no cost\nTypes:Creature Hero\nPT:1/1\n");
        server.library.addTokenScript("r_2_2_rebel",
                                      "Name:Rebel\nManaCost:no cost\nColors:red\nTypes:Creature Rebel\nPT:2/2\n");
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to.
    Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone(player, to), 0, 0), Response::RespOk);
                ges.sendToGame(game);
                return zone(player, to)->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Enters a card from hand onto @p player's battlefield through a real move command, so its triggers are offered.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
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
        return zone(player, ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerFrom(Server_Player *player, const Server_Card *source)
    {
        for (Server_Card *offer : zone(player, ZoneNames::STACK)->getCards()) {
            if (offer->isOfferedTrigger() && offer->getOfferedTriggerSource() == source) {
                return offer;
            }
        }
        return nullptr;
    }

    static int offerCount(Server_Player *player, const Server_Card *source)
    {
        int n = 0;
        for (Server_Card *offer : zone(player, ZoneNames::STACK)->getCards()) {
            n += offer->isOfferedTrigger() && offer->getOfferedTriggerSource() == source ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int countersOf(const Server_Card *card, const char *type)
    {
        const int id = card->counterIdForType(QString::fromLatin1(type));
        return id >= 0 ? card->getCounter(id) : 0;
    }

    /// The tokens on @p player's battlefield made from @p tokenScript.
    static QList<Server_Card *> tokens(Server_Player *player, const char *tokenScript)
    {
        QList<Server_Card *> out;
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getTokenScript() == QLatin1String(tokenScript)) {
                out.append(card);
            }
        }
        return out;
    }
};

// --- the expansions themselves ----------------------------------------------------------

CardFace faceOf(const QString &script)
{
    const CardScript parsed = CardScript::parse(script);
    EXPECT_EQ(parsed.faces.size(), 1);
    return parsed.faces.isEmpty() ? CardFace{} : parsed.faces[0];
}

TEST(T8_529KeywordExpansion, EvolveBecomesItsConditionedEntersTrigger)
{
    const CardFace face = faceOf(QStringLiteral("Name:Test Evolve\nManaCost:1 G\nTypes:Creature Beast\nPT:2/2\n"
                                                "K:Evolve\n"));
    ASSERT_EQ(face.triggers.size(), 1);
    const ScriptAbility &trigger = face.triggers.first();
    EXPECT_EQ(trigger.api, QStringLiteral("ChangesZone"));
    EXPECT_EQ(trigger.param(QStringLiteral("Destination")), QStringLiteral("Battlefield"));
    EXPECT_EQ(trigger.param(QStringLiteral("ValidCard")), QStringLiteral("Creature.YouCtrl+Other"));
    EXPECT_EQ(trigger.param(QStringLiteral("Condition")), QStringLiteral("Evolve"));
    EXPECT_EQ(trigger.param(QStringLiteral("TriggerZones")), QStringLiteral("Battlefield"));
    EXPECT_EQ(trigger.param(QStringLiteral("Execute")), QStringLiteral("EvolvePut"));
    const ScriptAbility put = ScriptAbility::parse(face.svars.value(QStringLiteral("EvolvePut")));
    EXPECT_EQ(put.api, QStringLiteral("PutCounter"));
    EXPECT_EQ(put.param(QStringLiteral("Defined")), QStringLiteral("Self"));
    EXPECT_EQ(put.param(QStringLiteral("CounterType")), QStringLiteral("P1P1"));
    EXPECT_EQ(put.param(QStringLiteral("CounterNum")), QStringLiteral("1"));

    // The whole face is supported: the keyword line and the trigger it expands to.
    const FaceSupport support = checkSupport(face);
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_TRUE(support.keywordLines.first().parsed) << support.keywordLines.first().reasons.join(",").toStdString();
    for (const AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.supported) << ability.source.toStdString() << ": "
                                       << ability.reasons.join(",").toStdString();
    }
}

TEST(T8_529KeywordExpansion, JobSelectAndForMirrodinMakeTheirOwnTokenChain)
{
    const CardFace job = faceOf(QStringLiteral("Name:Test Job Select\nManaCost:2\nTypes:Artifact Equipment\n"
                                               "K:Job select\nK:Equip:1\n"));
    ASSERT_EQ(job.triggers.size(), 1);
    EXPECT_EQ(job.triggers.first().param(QStringLiteral("Execute")), QStringLiteral("JobSelectToken"));
    const ScriptAbility jobToken = ScriptAbility::parse(job.svars.value(QStringLiteral("JobSelectToken")));
    EXPECT_EQ(jobToken.api, QStringLiteral("Token"));
    EXPECT_EQ(jobToken.param(QStringLiteral("TokenScript")), QStringLiteral("c_1_1_hero"));
    EXPECT_EQ(jobToken.param(QStringLiteral("RememberTokens")), QStringLiteral("True"));
    EXPECT_EQ(jobToken.param(QStringLiteral("SubAbility")), QStringLiteral("JobSelectAttach"));
    EXPECT_EQ(ScriptAbility::parse(job.svars.value(QStringLiteral("JobSelectAttach"))).param(QStringLiteral("Defined")),
              QStringLiteral("Remembered"));
    EXPECT_EQ(ScriptAbility::parse(job.svars.value(QStringLiteral("JobSelectCleanup")))
                  .param(QStringLiteral("ClearRemembered")),
              QStringLiteral("True"));

    const CardFace mirrodin = faceOf(QStringLiteral("Name:Test For Mirrodin\nManaCost:2\nTypes:Artifact Equipment\n"
                                                    "K:For Mirrodin\nK:Equip:1\n"));
    ASSERT_EQ(mirrodin.triggers.size(), 1);
    EXPECT_EQ(mirrodin.triggers.first().param(QStringLiteral("Execute")), QStringLiteral("ForMirrodinToken"));
    const ScriptAbility mirrodinToken = ScriptAbility::parse(mirrodin.svars.value(QStringLiteral("ForMirrodinToken")));
    EXPECT_EQ(mirrodinToken.param(QStringLiteral("TokenScript")), QStringLiteral("r_2_2_rebel"));
    EXPECT_EQ(mirrodinToken.param(QStringLiteral("SubAbility")), QStringLiteral("ForMirrodinAttach"));
    EXPECT_TRUE(mirrodin.svars.contains(QStringLiteral("ForMirrodinCleanup")));

    for (const CardFace &face : {job, mirrodin}) {
        const FaceSupport support = checkSupport(face);
        ASSERT_EQ(support.keywordLines.size(), 2); // the token keyword and Equip
        EXPECT_TRUE(support.keywordLines.first().parsed)
            << support.keywordLines.first().reasons.join(",").toStdString();
        for (const AbilitySupport &ability : support.abilities) {
            EXPECT_TRUE(ability.supported)
                << ability.source.toStdString() << ": " << ability.reasons.join(",").toStdString();
        }
    }
}

TEST(T8_529KeywordExpansion, AttachTokenKeywordsUseOurOwnReminderText)
{
    const QString livingWeapon =
        faceOf(QStringLiteral("Name:Test Living Weapon\nManaCost:2\nTypes:Artifact Equipment\n"
                              "K:Living Weapon\nK:Equip:1\n"))
            .triggers.first()
            .param(QStringLiteral("TriggerDescription"));
    const QString jobSelect = faceOf(QStringLiteral("Name:Test Job Select\nManaCost:2\nTypes:Artifact Equipment\n"
                                                    "K:Job select\nK:Equip:1\n"))
                                  .triggers.first()
                                  .param(QStringLiteral("TriggerDescription"));
    const QString forMirrodin = faceOf(QStringLiteral("Name:Test For Mirrodin\nManaCost:2\nTypes:Artifact Equipment\n"
                                                      "K:For Mirrodin\nK:Equip:1\n"))
                                     .triggers.first()
                                     .param(QStringLiteral("TriggerDescription"));

    EXPECT_EQ(livingWeapon, QStringLiteral("Living weapon: on entering, make a 0/0 black Phyrexian Germ token and "
                                           "attach this Equipment to it."));
    EXPECT_EQ(jobSelect, QStringLiteral("Job select: on entering, make a 1/1 colorless Hero token and attach this "
                                        "Equipment to it."));
    EXPECT_EQ(forMirrodin, QStringLiteral("For Mirrodin! On entering, make a 2/2 red Rebel and attach this Equipment "
                                          "to it."));
}

TEST(T8_529KeywordExpansion, TwoAttachTokenKeywordsKeepSeparateSvars)
{
    // TRAP: two Living-Weapon-style keywords on one card must not share Remembered or a cleanup.
    const CardFace face = faceOf(QStringLiteral("Name:Test Both\nManaCost:3\nTypes:Artifact Equipment\n"
                                                "K:Job select\nK:For Mirrodin\nK:Equip:2\n"));
    EXPECT_TRUE(face.svars.contains(QStringLiteral("JobSelectToken")));
    EXPECT_TRUE(face.svars.contains(QStringLiteral("ForMirrodinToken")));
    EXPECT_TRUE(face.svars.contains(QStringLiteral("JobSelectCleanup")));
    EXPECT_TRUE(face.svars.contains(QStringLiteral("ForMirrodinCleanup")));
    EXPECT_EQ(face.triggers.size(), 2);
}

TEST(T8_529KeywordExpansion, AKeywordWithAParameterStaysManual)
{
    // Only the bare keyword is expanded; another shape stays manual with its own reason.
    const FaceSupport evolve = checkSupport(
        faceOf(QStringLiteral("Name:Test Bad Evolve\nManaCost:1 G\nTypes:Creature Beast\nPT:2/2\nK:Evolve:1\n")));
    ASSERT_EQ(evolve.keywordLines.size(), 1);
    EXPECT_TRUE(evolve.keywordLines.first().reasons.contains(QStringLiteral("keyword:Evolve.shape")));
    const FaceSupport job = checkSupport(
        faceOf(QStringLiteral("Name:Test Bad Job\nManaCost:2\nTypes:Artifact Equipment\nK:Job select:1\n")));
    ASSERT_EQ(job.keywordLines.size(), 1);
    EXPECT_TRUE(job.keywordLines.first().reasons.contains(QStringLiteral("keyword:Job select.shape")));
}

// --- what the server plays --------------------------------------------------------------

TEST_F(T8_529EvolveJobSelectTest, EvolvePutsACounterOnlyForABiggerCreature)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = enter(p, "Test Evolve");
    ASSERT_NE(host, nullptr);

    // 1/1: neither power nor toughness is greater.
    ASSERT_NE(enter(p, "Test Small"), nullptr);
    EXPECT_EQ(offerCount(p, host), 0) << "a smaller creature does not evolve";
    // 2/2: equal is not greater.
    ASSERT_NE(enter(p, "Test Flat"), nullptr);
    EXPECT_EQ(offerCount(p, host), 0) << "an equal creature does not evolve";
    // 3/1: greater power.
    ASSERT_NE(enter(p, "Test Spiky"), nullptr);
    Server_Card *offer = offerFrom(p, host);
    ASSERT_NE(offer, nullptr) << "greater power evolves";
    ASSERT_EQ(resolve(p, offer), Response::RespOk);
    EXPECT_EQ(countersOf(host, "P1P1"), 1);
    // Undo takes the counter back as one unit.
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(countersOf(host, "P1P1"), 0);
    // 1/3: greater toughness.
    ASSERT_NE(enter(p, "Test Wall"), nullptr);
    offer = offerFrom(p, host);
    ASSERT_NE(offer, nullptr) << "greater toughness evolves";
    ASSERT_EQ(resolve(p, offer), Response::RespOk);
    EXPECT_EQ(countersOf(host, "P1P1"), 1);
}

TEST_F(T8_529EvolveJobSelectTest, JobSelectMakesAHeroAndAttachesTheEquipment)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *equipment = enter(p, "Test Job Select");
    ASSERT_NE(equipment, nullptr);
    Server_Card *offer = offerFrom(p, equipment);
    ASSERT_NE(offer, nullptr) << "K:Job select is an enters trigger";
    ASSERT_EQ(resolve(p, offer), Response::RespOk);
    ASSERT_EQ(tokens(p, "c_1_1_hero").size(), 1);
    Server_Card *hero = tokens(p, "c_1_1_hero").first();
    EXPECT_EQ(hero->getPT(), QStringLiteral("1/1"));
    EXPECT_EQ(equipment->getParentCard(), hero) << "the Equipment goes onto the Hero, not the other way round";
    EXPECT_TRUE(hero->getAttachedCards().contains(equipment));
}

TEST_F(T8_529EvolveJobSelectTest, ForMirrodinMakesARebelAndAttachesTheEquipment)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *equipment = enter(p, "Test For Mirrodin");
    ASSERT_NE(equipment, nullptr);
    Server_Card *offer = offerFrom(p, equipment);
    ASSERT_NE(offer, nullptr) << "K:For Mirrodin is an enters trigger";
    ASSERT_EQ(resolve(p, offer), Response::RespOk);
    ASSERT_EQ(tokens(p, "r_2_2_rebel").size(), 1);
    Server_Card *rebel = tokens(p, "r_2_2_rebel").first();
    EXPECT_EQ(rebel->getPT(), QStringLiteral("2/2"));
    EXPECT_EQ(equipment->getParentCard(), rebel);
    EXPECT_TRUE(rebel->getAttachedCards().contains(equipment));
}

TEST_F(T8_529EvolveJobSelectTest, UndoOfJobSelectRemovesTheHeroAndDetaches)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *equipment = enter(p, "Test Job Select");
    ASSERT_NE(equipment, nullptr);
    Server_Card *offer = offerFrom(p, equipment);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(p, offer), Response::RespOk);
    ASSERT_EQ(tokens(p, "c_1_1_hero").size(), 1);
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_TRUE(tokens(p, "c_1_1_hero").isEmpty());
    EXPECT_EQ(equipment->getParentCard(), nullptr);
}

} // namespace
