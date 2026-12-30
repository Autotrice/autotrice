/** @file t6u_animate_pump_effect_a_test.cpp
 *  @brief t6u-animate-pump-effect-a: Animate TgtZone stack targets, RemoveAllAbilities with same-line grants, Optional
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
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

// The lace targets a spell on the stack or a permanent (`TgtZone$ Stack,Battlefield`), like Chaoslace.
const char *kLace = "Name:Test Lace\nManaCost:R\nTypes:Instant\n"
                    "A:SP$ Animate | ValidTgts$ Card | TgtZone$ Stack,Battlefield | Colors$ Red | "
                    "OverwriteColors$ True | Duration$ Permanent | "
                    "SpellDescription$ Target spell or permanent becomes red.\n";
// The animation both takes the abilities away and grants a keyword: the grant is applied after the removal.
const char *kHexproofing = "Name:Test Hexproofing\nManaCost:1 U\nTypes:Instant\n"
                           "A:SP$ Animate | ValidTgts$ Creature | Power$ 1 | Toughness$ 1 | Keywords$ Hexproof | "
                           "RemoveAllAbilities$ True | "
                           "SpellDescription$ Target creature becomes 1/1, loses all abilities, gains hexproof.\n";
// "You may have it become..." - answered by the caster as it resolves.
const char *kMaybe = "Name:Test Maybe\nManaCost:U\nTypes:Instant\n"
                     "A:SP$ Animate | ValidTgts$ Creature | Power$ 3 | Toughness$ 3 | Optional$ True | "
                     "SpellDescription$ You may have target creature become 3/3.\n";

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"lace", kLace},
    {"hexproofing", kHexproofing},
    {"maybe", kMaybe},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 26; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Lace", "Test Hexproofing", "Test Maybe"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T6uAnimatePumpEffectATest : public ::testing::Test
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

    static bool move(Server_Player *player, Server_Card *card, const char *to)
    {
        CardToMove toMove;
        toMove.set_card_id(card->getId());
        GameEventStorage ges;
        return player->moveCard(ges, card->getZone(), {&toMove}, zone(player, to), 0, 0) == Response::RespOk;
    }

    bool isRed(const Server_Card *card) const
    {
        return serverrules::factsOf(server.library, card, true).colors.contains("Red");
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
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

    /// Answers the open question with option @p option (an index into the listed options).
    void answer(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc(0);
        ASSERT_EQ(player->cmdPromptResponse(response, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
};

// The support check reads the same shared TgtZone$ reader the resolve does: a lace on the stack or the battlefield
// is automated, an unknown zone is not.
TEST_F(T6uAnimatePumpEffectATest, SupportCheckReadsTgtZoneAndSameLineGrants)
{
    const auto reasons = [](const char *line) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, nullptr);
    };
    EXPECT_TRUE(reasons("SP$ Animate | ValidTgts$ Card | TgtZone$ Stack,Battlefield | Colors$ Red | "
                        "OverwriteColors$ True | Duration$ Permanent")
                    .isEmpty());
    EXPECT_TRUE(reasons("SP$ Animate | ValidTgts$ Card | TgtZone$ Battlefield | Colors$ Red").isEmpty());
    EXPECT_FALSE(reasons("SP$ Animate | ValidTgts$ Card | TgtZone$ Graveyard | Colors$ Red").isEmpty());
    // One effect: the removal applies first and the keyword grant after it.
    EXPECT_TRUE(reasons("SP$ Animate | Defined$ Self | RemoveAllAbilities$ True | Keywords$ Hexproof").isEmpty());
}

// "Target spell or permanent becomes red": the buff colours a spell on the stack too.
TEST_F(T6uAnimatePumpEffectATest, LaceChangesASpellsColorOnTheStack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    Server_Card *lace = put(players[0], "Test Lace", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(lace, nullptr);
    ASSERT_EQ(arrow(players[0], lace, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], lace, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const rules::CardFacts facts = serverrules::factsOf(server.library, bear, true);
    EXPECT_TRUE(facts.colors.contains("Red")) << facts.colors.join(',').toStdString();
    EXPECT_FALSE(facts.colors.contains("Green")) << facts.colors.join(',').toStdString();
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_FALSE(serverrules::factsOf(server.library, bear, true).colors.contains("Red"));
}

// #3010: a colour-change buff on a permanent spell stays across recomputeStatics on the stack and follows the spell
// one zone change onto the battlefield (CR 400.7a). Leaving the battlefield again ends it.
TEST_F(T6uAnimatePumpEffectATest, LacePersistsAcrossRecalculateAndFollowsPermanentSpellOntoBattlefield)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    Server_Card *lace = put(players[0], "Test Lace", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(lace, nullptr);
    ASSERT_EQ(arrow(players[0], lace, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], lace, ges), Response::RespOk) << refusalOf(ges).toStdString();

    game->recomputeStatics(ges);
    EXPECT_TRUE(serverrules::factsOf(server.library, bear, true).colors.contains("Red"));
    EXPECT_FALSE(serverrules::factsOf(server.library, bear, true).colors.contains("Green"));

    // Resolve the permanent spell onto the battlefield (one zone change from stack -> table).
    ASSERT_EQ(resolve(players[0], bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(bear->getZone()->getName(), QLatin1String(ZoneNames::TABLE));
    game->recomputeStatics(ges);
    EXPECT_TRUE(serverrules::factsOf(server.library, bear, true).colors.contains("Red"));
    EXPECT_FALSE(serverrules::factsOf(server.library, bear, true).colors.contains("Green"));

    ASSERT_TRUE(move(players[0], bear, ZoneNames::GRAVE));
    game->recomputeStatics(ges);
    EXPECT_FALSE(isRed(bear));
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

// Undoing the permanent spell leaves the colour on the spell; undoing the lace after that still takes it off.
TEST_F(T6uAnimatePumpEffectATest, UndoingThePermanentSpellKeepsTheLaceOnTheSpell)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    Server_Card *lace = put(players[0], "Test Lace", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(lace, nullptr);
    ASSERT_EQ(arrow(players[0], lace, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], lace, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // Twice: the buff survives being resolved and taken back more than once.
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(resolve(players[0], bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
        EXPECT_TRUE(isRed(bear)); // before any recompute
        ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
        ASSERT_EQ(bear->getZone()->getName(), QLatin1String(ZoneNames::STACK));
        game->recomputeStatics(ges);
        EXPECT_TRUE(isRed(bear));
    }
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_FALSE(isRed(bear));
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

// The lace's undo step still names its buff once the spell has become a permanent.
TEST_F(T6uAnimatePumpEffectATest, LaceUndoStepNamesTheBuffOnThePermanent)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    Server_Card *lace = put(players[0], "Test Lace", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(lace, nullptr);
    ASSERT_EQ(arrow(players[0], lace, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], lace, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const QList<EndOfTurnBuff> added = game->getEotBuffs();
    ASSERT_EQ(added.size(), 1);
    ASSERT_EQ(resolve(players[0], bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->removeEotBuffs(added);
    EXPECT_FALSE(isRed(bear));
}

// A spell that changes controller on the stack takes the buff's place with it.
TEST_F(T6uAnimatePumpEffectATest, LaceFollowsASpellToAnotherPlayersStack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    Server_Card *lace = put(players[0], "Test Lace", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(lace, nullptr);
    ASSERT_EQ(arrow(players[0], lace, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], lace, ges), Response::RespOk) << refusalOf(ges).toStdString();

    CardToMove toMove;
    toMove.set_card_id(bear->getId());
    const Server_AbstractPlayer::CrossOwnerMoves cross(players[0]);
    ASSERT_EQ(players[0]->moveCard(ges, bear->getZone(), {&toMove}, zone(players[1], ZoneNames::STACK), 0, 0),
              Response::RespOk);
    ASSERT_EQ(bear->getZone(), zone(players[1], ZoneNames::STACK));
    game->recomputeStatics(ges);
    EXPECT_TRUE(isRed(bear));
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().targetPlayerId, players[1]->getPlayerId());
    EXPECT_EQ(game->getEotBuffs().first().targetCardId, bear->getId());
}

// An ordinary move from the battlefield to the stack makes a new object: the colour does not come along.
TEST_F(T6uAnimatePumpEffectATest, LaceEndsWhenThePermanentIsPutOntoTheStack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    Server_Card *lace = put(players[0], "Test Lace", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(lace, nullptr);
    ASSERT_EQ(arrow(players[0], lace, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], lace, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(resolve(players[0], bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_TRUE(isRed(bear));

    ASSERT_TRUE(move(players[0], bear, ZoneNames::STACK));
    ASSERT_EQ(bear->getZone()->getName(), QLatin1String(ZoneNames::STACK));
    game->recomputeStatics(ges);
    EXPECT_FALSE(isRed(bear));
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

// A countered spell is a new object in the graveyard: the colour ends with it.
TEST_F(T6uAnimatePumpEffectATest, LaceEndsWhenTheSpellGoesElsewhere)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    Server_Card *lace = put(players[0], "Test Lace", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(lace, nullptr);
    ASSERT_EQ(arrow(players[0], lace, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], lace, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_TRUE(move(players[0], bear, ZoneNames::GRAVE));
    game->recomputeStatics(ges);
    EXPECT_FALSE(isRed(bear));
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

// The battlefield half of the same link still overwrites a permanent's colour.
TEST_F(T6uAnimatePumpEffectATest, LaceOverwritesAPermanentsColor)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *lace = put(players[0], "Test Lace", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(lace, nullptr);
    ASSERT_EQ(arrow(players[0], lace, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], lace, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const rules::CardFacts facts = serverrules::factsOf(server.library, bear, true);
    EXPECT_TRUE(facts.colors.contains("Red"));
    EXPECT_FALSE(facts.colors.contains("Green"));
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_FALSE(serverrules::factsOf(server.library, bear, true).colors.contains("Red"));
}

// Chromium-style: becomes 1/1, loses its abilities and gains hexproof. The keyword is granted by the same line as
// the removal, so it is not lost (nor merely uncertain).
TEST_F(T6uAnimatePumpEffectATest, RemoveAllAbilitiesKeepsTheKeywordGrantedByTheSameLine)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Hexproofing", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("1/1"));
    // The keyword grant survives the same line's removal: factsOf reads it confidently (not as an uncertain one).
    const rules::CardFacts facts = serverrules::factsOf(server.library, bear, true);
    EXPECT_TRUE(facts.keywords.contains("Hexproof")) << facts.keywords.join(',').toStdString();
    EXPECT_FALSE(facts.keywordsIncomplete);
}

// Optional$ True asks the caster: yes animates, no changes nothing, and a pending question is not a resolved effect.
TEST_F(T6uAnimatePumpEffectATest, OptionalAsksAndAppliesOnlyOnYes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Maybe", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::Confirm);
    answer(players[0], 0); // yes
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("3/3"));

    Server_Card *bear2 = put(players[0], "Test Bear");
    Server_Card *spell2 = put(players[0], "Test Maybe", ZoneNames::STACK);
    ASSERT_NE(bear2, nullptr);
    ASSERT_NE(spell2, nullptr);
    ASSERT_EQ(arrow(players[0], spell2, bear2), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], spell2, ges2), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(players[0], 1); // no
    game->recomputeStatics(ges2);
    EXPECT_EQ(bear2->getPT(), QString("2/2"));
}

} // namespace
