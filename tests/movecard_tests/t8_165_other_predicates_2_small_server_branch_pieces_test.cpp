/** @file t8_165_other_predicates_2_small_server_branch_pieces_test.cpp
 *  @brief TRAIN-T8-165-OTHER-PREDICATES-2-SMALL-SERVER-BRANCH-PIECES: the `Above` graveyard-order selector and
 *         `Spell.IsTargeting <selector>` on a stack object, plus the server branches that feed them.
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/valid_selector.h>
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
    // Nether Shadow's shape: an upkeep trigger from the graveyard counting creature cards above the source.
    {"above_upkeep", "Name:Test Above Upkeep\nManaCost:1 B\nTypes:Creature Spirit\nPT:1/1\n"
                     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Graveyard | "
                     "IsPresent$ Creature.YouOwn+Above | PresentZone$ Graveyard | PresentCompare$ GE3 | "
                     "Execute$ TrigGain\n"
                     "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    // Shiko and Narset's shape: the resolving spell targets a player.
    {"target_player_gate", "Name:Test Target Player Gate\nManaCost:R\nTypes:Instant\n"
                           "A:SP$ GainLife | LifeAmount$ 1 | ConditionDefined$ Self | "
                           "ConditionPresent$ Spell.IsTargeting Player\n"},
    // Orvar's shape: the resolving spell targets another permanent you control.
    {"target_perm_gate", "Name:Test Target Perm Gate\nManaCost:R\nTypes:Instant\n"
                         "A:SP$ GainLife | LifeAmount$ 1 | ConditionDefined$ Self | "
                         "ConditionPresent$ Spell.IsTargeting Valid Permanent.YouCtrl~Other\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear",    "Test Bear", "Test Bear", "Test Bear",    "Test Bear",
                             "Test Above Upkeep", "Test Above Upkeep", "Test Target Player Gate",
                             "Test Target Player Gate", "Test Target Perm Gate", "Test Target Perm Gate"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8165OtherPredicates2SmallServerBranchPiecesTest : public ::testing::Test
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
        game = nullptr;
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
                if (cards[i]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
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
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    static int lifeOf(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    Response::ResponseCode arrow(Server_Player *from, const Server_Card *source, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(source->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return from->cmdCreateArrow(cmd, rc, ges);
    }

    Response::ResponseCode setPhase(Server_Player *player, int phase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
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

// `Above`: the card sits above the selector's source in the same ordered zone (the server keeps a graveyard's top
// card first), so a lower index is above. Unknown where no source position was read.
TEST(ValidSelectorAbove, MatchesOnlyCardsAboveTheSource)
{
    rules::ValidSelector sel = rules::ValidSelector::parse("Creature.YouOwn+Above");
    EXPECT_TRUE(sel.isSupported());

    rules::CardFacts card;
    card.typesKnown = true;
    card.types = {"Creature"};
    card.ownerKnown = true;
    card.youOwn = true;
    EXPECT_EQ(sel.matches(card), rules::Match::Unknown) << "no graveyard position read";

    card.aboveSourceKnown = true;
    card.aboveSource = true;
    EXPECT_EQ(sel.matches(card), rules::Match::Yes);
    card.aboveSource = false;
    EXPECT_EQ(sel.matches(card), rules::Match::No);
}

// `Spell.IsTargeting <sel>`: the stack object's targets, as the server fills them from its arrows.
TEST(ValidSelectorIsTargeting, SupportedForms)
{
    EXPECT_TRUE(rules::ValidSelector::parse("Spell.IsTargeting Player").isSupported());
    EXPECT_TRUE(rules::ValidSelector::parse("Spell.IsTargeting Valid Permanent").isSupported());
    EXPECT_TRUE(rules::ValidSelector::parse("Spell.IsTargeting Valid Permanent.YouCtrl~Other").isSupported());
    EXPECT_FALSE(rules::ValidSelector::parse("Spell.IsTargeting Creature.blockingSource").isSupported());
}

TEST(ValidSelectorIsTargeting, MatchesCardAndPlayerTargets)
{
    auto target = std::make_shared<rules::CardFacts>();
    target->typesKnown = true;
    target->types = {"Creature"};
    target->youControlKnown = true;
    target->youControl = true;

    rules::CardFacts spell;
    spell.onStackZone = true;
    spell.stackTargetsKnown = true;
    spell.stackCasterId = 1;
    spell.targetCardFacts = {target};
    spell.targetPlayerIds = {2};

    EXPECT_EQ(rules::ValidSelector::parse("Spell.IsTargeting Creature").matches(spell), rules::Match::Yes);
    EXPECT_EQ(rules::ValidSelector::parse("Spell.IsTargeting Valid Permanent.YouCtrl~Other").matches(spell),
              rules::Match::Yes);
    EXPECT_EQ(rules::ValidSelector::parse("Spell.IsTargeting Player").matches(spell), rules::Match::Yes);
    EXPECT_EQ(rules::ValidSelector::parse("Spell.IsTargeting You").matches(spell), rules::Match::No);
    EXPECT_EQ(rules::ValidSelector::parse("Spell.IsTargeting Opponent").matches(spell), rules::Match::Yes);
    EXPECT_EQ(rules::ValidSelector::parse("Spell.IsTargeting Elf").matches(spell), rules::Match::No);

    rules::CardFacts unread; // targets not read: never a guessed No
    EXPECT_EQ(rules::ValidSelector::parse("Spell.IsTargeting Player").matches(unread), rules::Match::Unknown);
}

TEST_F(T8165OtherPredicates2SmallServerBranchPiecesTest, AboveCountsCreatureCardsAboveTheSourceInItsGraveyard)
{
    startGame();
    put(players[0], "Test Above Upkeep", ZoneNames::GRAVE); // first in, so the later bears go above it
    for (int i = 0; i < 3; ++i) {
        put(players[0], "Test Bear", ZoneNames::GRAVE);
    }
    ASSERT_EQ(setPhase(players[0], 1), Response::RespOk); // Upkeep
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = lifeOf(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 1);
}

TEST_F(T8165OtherPredicates2SmallServerBranchPiecesTest, AboveDoesNotCountCardsBelowTheSource)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE); // below: put in before the source
    put(players[0], "Test Above Upkeep", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_EQ(setPhase(players[0], 1), Response::RespOk); // Upkeep
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "only two creature cards are above the source";
}

TEST_F(T8165OtherPredicates2SmallServerBranchPiecesTest, SpellIsTargetingPlayer)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Target Player Gate", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    const int life = lifeOf(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[0]), life + 1);
}

TEST_F(T8165OtherPredicates2SmallServerBranchPiecesTest, SpellIsTargetingPlayerWithoutAPlayerTargetDoesNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Target Player Gate", ZoneNames::STACK);
    const int life = lifeOf(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(T8165OtherPredicates2SmallServerBranchPiecesTest, SpellIsTargetingPermanentYouControl)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Target Perm Gate", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    const int life = lifeOf(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[0]), life + 1);
}

TEST_F(T8165OtherPredicates2SmallServerBranchPiecesTest, SpellTargetingAnotherPlayersPermanentDoesNotCount)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Target Perm Gate", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    const int life = lifeOf(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[0]), life);
}

} // namespace
