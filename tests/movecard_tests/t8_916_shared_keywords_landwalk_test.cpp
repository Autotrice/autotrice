/** @file t8_916_shared_keywords_landwalk_test.cpp
 *  @brief t8-916: a shared `Landwalk` entry (Cairn Wanderer, Death-Mask Duplicant) grants every landwalk keyword of the
 *         cards the grant reads, with its land selector.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/keyword_grant.h>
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"cairn", "Name:Test Cairn\nManaCost:3 B\nTypes:Creature Shapeshifter\nPT:2/2\n"
              "S:Mode$ Continuous | EffectZone$ Battlefield | AffectedDefined$ Self | AddKeyword$ Flying & Landwalk & "
              "Protection | SharedKeywordsZone$ Graveyard | SharedRestrictions$ Creature\n"},
    {"dup", "Name:Test Duplicant\nManaCost:4\nTypes:Artifact Creature Shapeshifter\nPT:2/4\n"
            "A:AB$ ChangeZone | Cost$ 0 | Imprint$ True | Origin$ Graveyard | Destination$ Exile | "
            "ValidTgts$ Creature.YouOwn | SpellDescription$ Exile target creature card from your graveyard.\n"
            "T:Mode$ ChangesZone | Origin$ Exile | Destination$ Any | Static$ True | ValidCard$ "
            "Card.IsImprinted+ExiledWithSource | Execute$ DBForget\n"
            "SVar:DBForget:DB$ Bookkeeping | ForgetImprinted$ TriggeredCard\n"
            "S:Mode$ Continuous | EffectZone$ Battlefield | AffectedDefined$ Self | AddKeyword$ Flying & Landwalk | "
            "SharedKeywordsZone$ Exile | SharedRestrictions$ Card.IsImprinted+ExiledWithSource\n"},
    {"walker", "Name:Test Forestwalker\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\nK:Landwalk:Forest\n"},
    {"islander", "Name:Test Islandwalker\nManaCost:2 U\nTypes:Creature Merfolk\nPT:2/2\nK:Landwalk:Island\n"},
    {"wall", "Name:Test Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:0/4\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Cairn", "Test Duplicant", "Test Forestwalker", "Test Islandwalker",
                             "Test Forestwalker", "Forest", "Test Wall"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8916Test : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        return player->processGameCommand(command, rc, ges);
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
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
        GameEventStorage ges;
        EXPECT_EQ(send(player, command, ges), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to @p to.
    Server_Card *put(Server_Player *player, const QString &name, const char *to)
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
                    cardMove.set_card_id(i);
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
        return move(player, inHand, to);
    }

    /// Reads the real Forge script of @p file ("c/cairn_wanderer.txt").
    static QString forgeScript(const QString &file)
    {
        QFile f(qEnvironmentVariable("FORGE_CARDSFOLDER") + "/" + file);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    }

    GrantedKeywords kw(const Server_Card *card)
    {
        return grantedKeywordsOf(game, server.library, card);
    }
};

TEST_F(T8916Test, RealForgeScriptsPassCheckSupport)
{
    for (const char *file : {"c/cairn_wanderer.txt", "d/death_mask_duplicant.txt"}) {
        const QString text = forgeScript(file);
        if (text.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        rules::CardScriptLibrary lib;
        lib.addScript(file, text);
        const QString name = text.section('\n', 0, 0).mid(5).trimmed();
        const auto found = lib.find(name);
        ASSERT_TRUE(found) << file;
        const rules::FaceSupport support = rules::checkSupport(found.script->faces[0]);
        EXPECT_FALSE(support.vetoed) << file << ": " << support.vetoReasons.join("; ").toStdString();
    }
}

TEST_F(T8916Test, CairnGainsTheLandwalkOfAGraveyardWalker)
{
    startGame();
    Server_Card *cairn = put(players[0], "Test Cairn", ZoneNames::TABLE);
    ASSERT_NE(cairn, nullptr);
    EXPECT_TRUE(kw(cairn).keywords.isEmpty());
    put(players[0], "Test Bear", ZoneNames::GRAVE); // no walker there: nothing granted
    EXPECT_TRUE(kw(cairn).keywords.isEmpty());
    Server_Card *walker = put(players[1], "Test Forestwalker", ZoneNames::GRAVE);
    ASSERT_NE(walker, nullptr);
    EXPECT_EQ(kw(cairn).keywords, QStringList{"Landwalk:Forest"});
    put(players[0], "Test Islandwalker", ZoneNames::GRAVE);
    const QStringList both = kw(cairn).keywords;
    EXPECT_TRUE(both.contains("Landwalk:Forest"));
    EXPECT_TRUE(both.contains("Landwalk:Island"));
    // Leaving the graveyard takes the keyword back.
    move(players[1], walker, ZoneNames::EXILE);
    EXPECT_EQ(kw(cairn).keywords, QStringList{"Landwalk:Island"});
}

TEST_F(T8916Test, CairnForestwalkRestrictsBlocksInRealCombat)
{
    startGame();
    Server_Card *cairn = put(players[0], "Test Cairn", ZoneNames::TABLE);
    put(players[1], "Test Forestwalker", ZoneNames::GRAVE);
    Server_Card *wall = put(players[1], "Test Wall", ZoneNames::TABLE);
    put(players[1], "Forest", ZoneNames::TABLE);
    ASSERT_TRUE(cairn && wall);
    game->setActivePhase(5);
    Command_DeclareAttacker attack;
    attack.set_card_id(cairn->getId());
    attack.set_defender_player_id(1);
    attack.set_defender_card_id(-1);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges2), Response::RespOk);
    game->setActivePhase(6);
    Command_DeclareBlocker blockCmd;
    blockCmd.set_card_id(wall->getId());
    blockCmd.set_attacker_player_id(0);
    blockCmd.set_attacker_card_id(cairn->getId());
    GameEventStorage ges3;
    EXPECT_EQ(players[1]->cmdDeclareBlocker(blockCmd, rc, ges3), Response::RespContextError)
        << "forestwalk: no block while the defender controls a Forest";
}

TEST_F(T8916Test, UnreadableGraveyardCardKeepsTheFoundLandwalksUnknown)
{
    startGame();
    Server_Card *cairn = put(players[0], "Test Cairn", ZoneNames::TABLE);
    put(players[0], "Test Forestwalker", ZoneNames::GRAVE);
    EXPECT_FALSE(kw(cairn).unknown);
    Server_Card *hidden = put(players[1], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(hidden, nullptr);
    hidden->setFaceDown(true);
    const GrantedKeywords result = kw(cairn);
    EXPECT_TRUE(result.keywords.contains("Landwalk:Forest"));
    EXPECT_FALSE(result.keywords.contains("Landwalk"));
    EXPECT_TRUE(result.unknown) << "a face-down card may carry more landwalks";
}

TEST_F(T8916Test, DuplicantReadsOnlyTheCardsExiledWithItAndUndoes)
{
    startGame();
    Server_Card *dup = put(players[0], "Test Duplicant", ZoneNames::TABLE);
    Server_Card *stray = put(players[0], "Test Forestwalker", ZoneNames::EXILE);
    ASSERT_TRUE(dup && stray);
    EXPECT_TRUE(kw(dup).keywords.isEmpty());
    Server_Card *own = put(players[0], "Test Islandwalker", ZoneNames::GRAVE);
    Server_Card *second = put(players[0], "Test Forestwalker", ZoneNames::GRAVE);
    ASSERT_TRUE(own && second);
    const auto imprint = [&](Server_Card *target) {
        Command_ActivateAbility activate;
        activate.set_card_id(dup->getId());
        activate.set_ability_index(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, ges), Response::RespOk);
        Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
        Command_CreateArrow arrow;
        arrow.set_start_player_id(0);
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(ability->getId());
        arrow.set_target_player_id(0);
        arrow.set_target_zone(ZoneNames::GRAVE);
        arrow.set_target_card_id(target->getId());
        GameEventStorage arrowGes;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);
        Command_ResolveCard resolve;
        resolve.set_card_id(ability->getId());
        GameEventStorage done;
        ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, done), Response::RespOk);
    };
    imprint(own);
    EXPECT_EQ(dup->getImprintedCards().size(), 1);
    EXPECT_EQ(kw(dup).keywords, QStringList{"Landwalk:Island"});
    imprint(second);
    const QStringList both = kw(dup).keywords;
    EXPECT_TRUE(both.contains("Landwalk:Island") && both.contains("Landwalk:Forest"));
    // Undo takes the second imprint and its walk back.
    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(dup->getImprintedCards().size(), 1);
    EXPECT_EQ(kw(dup).keywords, QStringList{"Landwalk:Island"});
    // The imprinted card leaving exile takes its walk away.
    ASSERT_EQ(dup->getImprintedCards().size(), 1);
    Server_Card *imprinted = dup->getImprintedCards().first();
    ASSERT_EQ(imprinted->getZone()->getName(), QString(ZoneNames::EXILE));
    move(players[0], imprinted, ZoneNames::GRAVE);
    const QStringList after = kw(dup).keywords;
    EXPECT_TRUE(after.isEmpty()) << after.join(",").toStdString();
}

} // namespace
