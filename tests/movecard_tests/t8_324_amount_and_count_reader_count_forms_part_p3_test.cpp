/** @file t8_324_amount_and_count_reader_count_forms_part_p3_test.cpp
 *  @brief t8-324: `Count$Bargain.A.B`, `Collected$Amount` read as "was evidence collected", and `AffectedX` over the
 *         Equipment attached to each affected creature. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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

const char *kBargain = "Name:Test Torch\nManaCost:R\nTypes:Instant\nK:Bargain\n"
                       "A:SP$ GainLife | LifeAmount$ X\nSVar:X:Count$Bargain.3.2\n";
const char *kMask = "Name:Test Mask\nManaCost:U\nTypes:Instant\n"
                    "S:Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ Spell | "
                    "Cost$ CollectEvidence<6>\n"
                    "A:SP$ GainLife | LifeAmount$ X\nSVar:X:Count$Compare Z GE1.1.4\nSVar:Z:Collected$Amount\n";
const char *kBruenorStatic =
    "Name:Test Bruenor\nManaCost:2 R W\nTypes:Legendary Creature Dwarf\nPT:5/3\n"
    "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AffectedZone$ Battlefield | AddPower$ AffectedX\n"
    "SVar:AffectedX:Count$Valid Equipment.Attached/Times.2\n";
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";
const char *kSword = "Name:Test Sword\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:1\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Torch", "Test Mask", "Test Bruenor", "Test Bear", "Test Bear", "Test Sword",
                             "Test Sword", "Test Sword"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}
class T8324CountFormsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("torch", kBargain);
        server.library.addScript("mask", kMask);
        server.library.addScript("bruenor", kBruenorStatic);
        server.library.addScript("bear", kBear);
        server.library.addScript("sword", kSword);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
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
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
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

    /// Answers the open "was the additional cost paid?" prompt with option @p index (0 paid, 1 not paid); negative
    /// cancels it.
    void answer(Server_Player *player, int index)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        if (index < 0) {
            cmd.set_cancel(true);
        } else {
            cmd.add_option(index);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }
};

QStringList reasonsOf(const char *script)
{
    const rules::CardFace face = rules::CardScript::parse(QString::fromLatin1(script)).faces.first();
    const rules::FaceSupport support = rules::checkSupport(face);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    return reasons;
}

rules::CardFace faceOf(const char *script)
{
    return rules::CardScript::parse(QString::fromLatin1(script)).faces.first();
}

TEST(T8324CountFormsParse, BargainSpellingIsReadAndAsked)
{
    EXPECT_TRUE(rules::CountExpr::parseAmount("Count$Bargain.3.2", {}).isSupported());
    EXPECT_TRUE(rules::readsBargainedState(faceOf(kBargain)));
    EXPECT_EQ(reasonsOf(kBargain), QStringList{});
}

TEST(T8324CountFormsParse, CollectedIsAYesNoOfTheOwnCollectEvidenceCost)
{
    EXPECT_EQ(reasonsOf(kMask), QStringList{});
    EXPECT_TRUE(rules::readsOptionalCostPaid(faceOf(kMask)));
    // Behind the Mask's own lines.
    EXPECT_EQ(reasonsOf("Name:Test Behind\nTypes:Instant\n"
                        "S:Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ Spell | "
                        "Cost$ CollectEvidence<6>\n"
                        "A:SP$ Animate | ValidTgts$ Artifact,Creature | Power$ X | Toughness$ Y | "
                        "Types$ Artifact,Creature\n"
                        "SVar:X:Count$Compare Z GE1.1.4\nSVar:Y:Count$Compare Z GE1.1.3\n"
                        "SVar:Z:Collected$Amount\n"),
              QStringList{});
    // The number of evidence cards is not known, only whether the cost was paid.
    const QMap<QString, QString> svars = {{"Z", "Collected$Amount"}};
    for (const char *amount : {"Z", "Count$Compare Z GE2.1.4", "Count$Compare Z EQ1.1.4"}) {
        EXPECT_FALSE(rules::CountExpr::parseAmount(amount, svars).isSupported()) << amount;
    }
    // Without a CollectEvidence cost of its own nothing asks, so the amount is left unanswered (manual).
    EXPECT_FALSE(rules::readsOptionalCostPaid(faceOf("Name:Test Orphan\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ X\n"
                                                     "SVar:X:Count$Compare Z GE1.1.4\nSVar:Z:Collected$Amount\n")));
}

TEST(T8324CountFormsParse, AffectedXCountsTheEquipmentAttachedToEachCreature)
{
    const rules::PtStatic s = rules::PtStatic::parse(
        rules::ScriptAbility::parse("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ AffectedX"),
        {{"AffectedX", "Count$Valid Equipment.Attached/Times.2"}});
    EXPECT_EQ(s.kind, rules::PtStatic::Additive);
    EXPECT_TRUE(s.power.perAffected);
    // Other attachment words stay refused.
    for (const char *svar : {"Count$Valid Creature.equipped+Attached.Foo", "Count$Valid Card.AttachedBy"}) {
        const rules::PtStatic other = rules::PtStatic::parse(
            rules::ScriptAbility::parse("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ AffectedX"),
            {{"AffectedX", svar}});
        EXPECT_EQ(other.kind, rules::PtStatic::Unsupported) << svar;
    }
}

TEST_F(T8324CountFormsTest, BargainAnswerPicksTheAmountAndUndoes)
{
    for (const int option : {0, 1}) {
        startGame();
        Server_Player *p = players[0];
        Server_Card *spell = put(p, "Test Torch", ZoneNames::STACK);
        GameEventStorage ges;
        resolve(p, spell, ges);
        answer(p, option);
        EXPECT_EQ(p->getLifeTotal(), option == 0 ? 43 : 42);
        EXPECT_EQ(undoResolve(p), Response::RespOk);
        EXPECT_EQ(p->getLifeTotal(), 40);
        delete game;
        game = nullptr;
    }
}

TEST_F(T8324CountFormsTest, CollectedAnswerPicksTheAmountAndUndoes)
{
    for (const int option : {0, 1}) {
        startGame();
        Server_Player *p = players[0];
        Server_Card *spell = put(p, "Test Mask", ZoneNames::STACK);
        GameEventStorage ges;
        resolve(p, spell, ges);
        answer(p, option);
        EXPECT_EQ(p->getLifeTotal(), option == 0 ? 41 : 44);
        EXPECT_EQ(undoResolve(p), Response::RespOk);
        EXPECT_EQ(p->getLifeTotal(), 40);
        delete game;
        game = nullptr;
    }
}

TEST_F(T8324CountFormsTest, AffectedXFollowsAttachAndDetach)
{
    startGame();
    Server_Card *bruenor = put(players[0], "Test Bruenor");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *mine = put(players[0], "Test Sword");
    Server_Card *loose = put(players[0], "Test Sword");
    Server_Card *foreign = put(players[1], "Test Sword");
    ASSERT_TRUE(bruenor && bear && theirs && mine && loose && foreign);
    const auto recompute = [this] {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    };
    recompute();
    EXPECT_EQ(bear->getPT(), "2/2"); // unattached Equipment counts for nobody
    mine->setParentCard(bear);
    foreign->setParentCard(bear);
    recompute();
    EXPECT_EQ(bear->getPT(), "6/2"); // two attached, +2/+0 each, whoever controls them
    EXPECT_EQ(bruenor->getPT(), "5/3");
    EXPECT_EQ(theirs->getPT(), "2/2");
    mine->setParentCard(bruenor);
    recompute();
    EXPECT_EQ(bear->getPT(), "4/2");
    EXPECT_EQ(bruenor->getPT(), "7/3");
    mine->setParentCard(nullptr);
    foreign->setParentCard(nullptr);
    recompute();
    EXPECT_EQ(bear->getPT(), "2/2");
    EXPECT_EQ(bruenor->getPT(), "5/3");
}

} // namespace
