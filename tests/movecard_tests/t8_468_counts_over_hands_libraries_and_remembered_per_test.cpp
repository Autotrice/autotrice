/** @file t8_468_counts_over_hands_libraries_and_remembered_per_test.cpp
 *  @brief TRAIN-T8-468-COUNTS-OVER-HANDS-LIBRARIES-AND-REMEMBERED-PER: Focused slice tests.
 *         `PlayerCountOpponents$HasPropertycontrolsPermanent.IsRemembered` counts the opponents controlling a
 *         permanent an earlier link of the resolve remembered, and `OriginalHost$...` counts the card that
 *         granted the resolving ability. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_lost_abilities.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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
    // Remembers a permanent an earlier link targeted, then counts the opponents controlling a remembered permanent.
    {"rememberer", "Name:Test Rememberer\nManaCost:1 U\nTypes:Sorcery\n"
                   "A:SP$ TargetOnly | ValidTgts$ Permanent | RememberObjects$ Targeted | SubAbility$ DBDraw | "
                   "SpellDescription$ Remember target permanent, then draw a card for each opponent controlling a "
                   "remembered permanent.\n"
                   "SVar:DBDraw:DB$ Draw | NumCards$ "
                   "PlayerCountOpponents$HasPropertycontrolsPermanent.IsRemembered | "
                   "SpellDescription$ Draw a card for each opponent controlling a remembered permanent.\n"},
    // Grants a creature an activated ability that deals damage equal to the counters on the grantor.
    {"training", "Name:Test Training Relic\nManaCost:1 W\nTypes:Artifact\n"
                 "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ TrainingShot\n"
                 "SVar:TrainingShot:AB$ DealDamage | Cost$ T | ValidTgts$ Any | "
                 "NumDmg$ Count$OriginalHost$CardCounters.ALL | "
                 "SpellDescription$ This deals damage equal to the counters on the card that granted it.\n"},
    {"counterer", "Name:Test Counter Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                  "A:AB$ DealDamage | Cost$ T | ValidTgts$ Any | "
                  "NumDmg$ Count$OriginalHost$CardCounters.ALL | "
                  "SpellDescription$ This deals damage equal to its counters.\n"},
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    // Reveals the targeted opponent's hand, then counts the Mountains and red cards in it.
    {"revealer", "Name:Test Revealer\nManaCost:1 U\nTypes:Sorcery\n"
                 "A:SP$ RevealHand | ValidTgts$ Opponent | SubAbility$ DBDraw | "
                 "SpellDescription$ Target opponent reveals their hand. Draw a card for each Mountain and red card "
                 "in it.\n"
                 "SVar:DBDraw:DB$ Draw | NumCards$ "
                 "Count$ValidHand Mountain.TargetedPlayerCtrl,Card.TargetedPlayerCtrl+Red\n"},
    // Targets an opponent without revealing their hand: the same count must stay manual.
    {"peeker", "Name:Test Peeker\nManaCost:1 U\nTypes:Sorcery\n"
               "A:SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | NumCards$ Count$ValidHand Mountain.TargetedPlayerCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Rememberer", "Test Training Relic", "Test Counter Bear",
                             "Test Revealer", "Test Peeker"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Mountain", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8468CountsOverHandsLibrariesAndRememberedPerTest : public ::testing::Test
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

    static bool moveOneFromDeck(Server_Player *player, const QString &name, const char *to)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                return player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, to), 0, 0) ==
                       Response::RespOk;
            }
        }
        return false;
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

    /// Points the spell or ability token @p start at the card @p target.
    static Response::ResponseCode arrow(Server_Player *player, Server_Card *start, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(start->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Points the spell or ability token @p start at the player @p target.
    static Response::ResponseCode arrowAtPlayer(Server_Player *player, Server_Card *start, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(start->getId());
        cmd.set_target_player_id(target->getPlayerId());
        cmd.set_target_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    void settle()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
        ges.sendToGame(game);
    }

    void attach(Server_Player *player, Server_Card *aura, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(aura->getId());
        cmd.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdAttachCard(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        settle();
    }

    /// Activates the ability @p key the card @p grantor grants on @p card, and returns the ability token.
    Response::ResponseCode activate(Server_Player *player,
                                    Server_Card *card,
                                    const std::string &key,
                                    Server_Card **token = nullptr)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_key(key);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        ges.sendToGame(game);
        if (token) {
            *token = nullptr;
            for (Server_Card *c : player->getZones().value(ZoneNames::STACK)->getCards()) {
                if (c->isOfferedAbility()) {
                    *token = c;
                }
            }
        }
        return code;
    }

    static std::string grantKey(const Server_Card *grantor, const char *svar)
    {
        return QStringLiteral("G:%1:%2:%3")
            .arg(grantor->getZone()->getPlayer()->getPlayerId())
            .arg(grantor->getId())
            .arg(QLatin1String(svar))
            .toStdString();
    }

    static int lifeOf(const Server_Player *player)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == QLatin1String("life")) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int handSize(const Server_Player *player)
    {
        return player->getZones().value(ZoneNames::HAND)->getCards().size();
    }
};

// The count over remembered permanents is an opponent count: one opponent controls the remembered permanent.
TEST_F(T8468CountsOverHandsLibrariesAndRememberedPerTest, OpponentControllingARememberedPermanentCounts)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Rememberer", ZoneNames::STACK);
    ASSERT_TRUE(theirs && spell);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    const int before = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), before + 1) << "the targeted opponent controls the remembered permanent";
}

// The same count is zero when no opponent controls the remembered permanent (it is the caster's own).
TEST_F(T8468CountsOverHandsLibrariesAndRememberedPerTest, RememberedPermanentYouControlCountsNoOpponent)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Rememberer", ZoneNames::STACK);
    ASSERT_TRUE(mine && spell);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    const int before = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), before) << "no opponent controls the remembered permanent";
}

// The granted DealDamage line's amount is a count over the grantor, which the grant reader must accept.
TEST_F(T8468CountsOverHandsLibrariesAndRememberedPerTest, GrantedDamageWithOriginalHostCountIsSupported)
{
    rules::CardFace face;
    face.svars.insert(QStringLiteral("ArcheryX"), QStringLiteral("OriginalHost$CardCounters.ARROW"));
    face.svars.insert(QStringLiteral("ArcheryDamage"),
                      QStringLiteral("AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ ArcheryX"));
    const QStringList reasons = rules::checkStaticLine(
        face, rules::ScriptAbility::parse(QStringLiteral(
                  "Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddAbility$ ArcheryDamage")));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(QLatin1Char(',')).toStdString();
    const rules::AbilityGrant grant = rules::AbilityGrant::parse(
        rules::ScriptAbility::parse(QStringLiteral(
            "Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddAbility$ ArcheryDamage")),
        face);
    EXPECT_TRUE(grant.present);
    EXPECT_TRUE(grant.activatedOnly) << grant.unsupported.join(QLatin1Char(',')).toStdString();
    const rules::ScriptAbility grantedLine = rules::grantedAbilityLine(face, QStringLiteral("ArcheryDamage"));
    EXPECT_TRUE(rules::grantedActivationRuns(face, grantedLine, true));
}

// A printed ability's count reads its own source: the counters on the creature are the damage.
TEST_F(T8468CountsOverHandsLibrariesAndRememberedPerTest, DISABLED_PrintedAbilityCountsCountersOnOriginalHost)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Counter Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bear);
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("TRAINING"), 2));
    settle();
    Command_ActivateAbility cmd;
    cmd.set_card_id(bear->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(false);
    ResponseContainer rc(0);
    GameEventStorage activated;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, activated), Response::RespOk)
        << noticeText(activated).toStdString();
    activated.sendToGame(game);
    Server_Card *token = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->isOfferedAbility()) {
            token = c;
        }
    }
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrowAtPlayer(players[0], token, players[1]), Response::RespOk);
    const int life = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), life - 2) << "two counters on the source of the ability";
}

// A hand an earlier link revealed is counted card by card for the targeted player.
TEST_F(T8468CountsOverHandsLibrariesAndRememberedPerTest, DISABLED_RevealedTargetHandCountsItsMatchingCards)
{
    startGame();
    ASSERT_TRUE(moveOneFromDeck(players[1], "Mountain", ZoneNames::HAND));
    ASSERT_TRUE(moveOneFromDeck(players[1], "Mountain", ZoneNames::HAND));
    int mountains = 0;
    for (const Server_Card *card : zone(players[1], ZoneNames::HAND)->getCards()) {
        mountains += card->getName() == QLatin1String("Mountain") ? 1 : 0;
    }
    ASSERT_GE(mountains, 2);
    Server_Card *spell = put(players[0], "Test Revealer", ZoneNames::STACK);
    ASSERT_TRUE(spell);
    ASSERT_EQ(arrowAtPlayer(players[0], spell, players[1]), Response::RespOk);
    const int before = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), before + mountains);
}

// Without the reveal the target's hand contents are hidden: the count stays manual and nothing is drawn.
TEST_F(T8468CountsOverHandsLibrariesAndRememberedPerTest, DISABLED_UnrevealedTargetHandIsNotCounted)
{
    startGame();
    ASSERT_TRUE(moveOneFromDeck(players[1], "Mountain", ZoneNames::HAND));
    Server_Card *spell = put(players[0], "Test Peeker", ZoneNames::STACK);
    ASSERT_TRUE(spell);
    ASSERT_EQ(arrowAtPlayer(players[0], spell, players[1]), Response::RespOk);
    const int before = handSize(players[0]);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), before);
}

} // namespace
