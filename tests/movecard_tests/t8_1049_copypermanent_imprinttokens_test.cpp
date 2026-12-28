/** @file t8_1049_copypermanent_imprinttokens_test.cpp
 *  @brief t8-1049: CopyPermanent ImprintTokens$ and Defined$ TriggeredAttackerLKICopy (Shredder, Shadow Master;
 * Kharasha Foothills; Form of the Stax Player): t8-1049: CopyPermanent ImprintTokens$ and Defined$
 * TriggeredAttackerLKICopy (Shredder, Shadow Master; Kharasha Foothills; Form of the Stax Player) Uses made-up scripts
 * only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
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
    // Made-up commander: each opponent but the defender gets a nonlegendary attacking copy of the attacker.
    {"shadow",
     "Name:Test Shadow\nManaCost:2 B\nTypes:Legendary Creature Ninja\nPT:3/3\n"
     "T:Mode$ Attacks | ValidCard$ Card.Self | Attacked$ Player | Execute$ TrigCopy | TriggerZones$ Battlefield | "
     "TriggerDescription$ x\n"
     "SVar:TrigCopy:DB$ RepeatEach | RepeatPlayers$ OppNonTriggeredDefender | RepeatSubAbility$ DBCopy\n"
     "SVar:DBCopy:DB$ CopyPermanent | Defined$ TriggeredAttackerLKICopy | TokenAttacking$ Remembered | "
     "TokenTapped$ True | ImprintTokens$ True | NonLegendary$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i < 3 ? "Test Shadow" : "Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T81049CopypermanentImprinttokensTest : public ::testing::Test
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

constexpr int kDeclareAttackers = 5;

TEST_F(T81049CopypermanentImprinttokensTest, SupportCheckAcceptsImprintTokensAndAttackerLKI)
{
    using rules::ScriptAbility;
    const auto reasons = [](const char *line) {
        return rules::checkAbilityLink(ScriptAbility::parse(line), false, nullptr);
    };
    const QStringList why = reasons("DB$ CopyPermanent | Defined$ TriggeredAttackerLKICopy | TokenTapped$ True | "
                                    "NonLegendary$ True | ImprintTokens$ True");
    EXPECT_EQ(why.join(QStringLiteral(",")), QString());
    EXPECT_FALSE(reasons("DB$ CopyPermanent | Defined$ Self | ImprintTokens$ Maybe").isEmpty());
}

TEST_F(T81049CopypermanentImprinttokensTest, CopiesAttackOtherOpponentsAndUndo)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *shadow = put(players[0], "Test Shadow");
    ASSERT_NE(shadow, nullptr);
    ResponseContainer rc(0);
    Command_DeclareAttacker decl;
    decl.set_card_id(shadow->getId());
    decl.set_defender_player_id(players[1]->getPlayerId());
    decl.set_defender_card_id(-1);
    {
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(decl, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    {
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    ges.sendToGame(game);

    const QList<Server_Card *> table = zone(players[0], ZoneNames::TABLE)->getCards();
    ASSERT_EQ(table.size(), 2) << "one copy, for the one opponent that is not the defender";
    Server_Card *token = table.last();
    EXPECT_EQ(token->getName(), QStringLiteral("Test Shadow"));
    EXPECT_TRUE(token->getTapped());
    EXPECT_TRUE(token->getAttacking());
    bool attacksP3 = false;
    for (const CombatAttack &attack : game->getCombat().getAttacks()) {
        if (attack.attackerCardId == token->getId()) {
            attacksP3 = attack.defenderPlayerId == players[2]->getPlayerId();
        }
    }
    EXPECT_TRUE(attacksP3);
    EXPECT_EQ(shadow->getImprintedCards(), QList<Server_Card *>{token}) << "the copy is imprinted on the source";

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    undoGes.sendToGame(game);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(game->getCombat().getAttacks().size(), 1);
    EXPECT_TRUE(shadow->getImprintedCards().isEmpty()) << "undo clears the imprint";
}

TEST_F(T81049CopypermanentImprinttokensTest, AutomationOffAutomatesNothing)
{
    startGame(false, false);
    put(players[0], "Test Shadow");
    game->setActivePhase(kDeclareAttackers);
    EXPECT_FALSE(game->getCombat().isActive());
}

} // namespace
