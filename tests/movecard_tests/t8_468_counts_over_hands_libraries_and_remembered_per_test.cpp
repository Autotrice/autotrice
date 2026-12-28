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
    {"goblin", "Name:Test Goblin\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"},
    // #2758: returns permanents, then counts the opponents who control one of them (Sudden Salvation's lines).
    {"salvation",
     "Name:Test Salvation\nManaCost:2 W W\nTypes:Instant\n"
     "A:SP$ ChangeZone | ValidTgts$ Permanent.ThisTurnEnteredFrom_Battlefield | TargetMin$ 0 | "
     "TargetMax$ 3 | Origin$ Graveyard | Destination$ Battlefield | Tapped$ True | RememberChanged$ True | "
     "SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ X | Defined$ You | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:PlayerCountOpponents$HasPropertycontrolsPermanent.IsRemembered\n"},
    // Mills, then counts the milled lands where they landed.
    {"confession", "Name:Test Confession\nManaCost:4 U\nTypes:Sorcery\n"
                   "A:SP$ Mill | NumCards$ 3 | ValidTgts$ Player | RememberMilled$ True | SubAbility$ DBDraw\n"
                   "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | SubAbility$ DBCleanup\n"
                   "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                   "SVar:X:Remembered$Valid Land.inZoneGraveyard\n"},
    {"rebuilder", "Name:Test Rebuilder\nManaCost:3 U\nTypes:Sorcery\n"
                  "A:SP$ Mill | NumCards$ 3 | ValidTgts$ Opponent | RememberMilled$ True | SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | SubAbility$ DBCleanup\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                  "SVar:X:Count$ValidGraveyard Land.IsRemembered\n"},
    // T8-651: exiles the top three cards of its caster's library, then counts the exiled lands where they landed.
    {"exiler",
     "Name:Test Exiler\nManaCost:3 U\nTypes:Sorcery\n"
     "A:SP$ Dig | Defined$ You | DigNum$ 3 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True | "
     "SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:Count$ValidExile Land.IsRemembered\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Rememberer", "Test Training Relic", "Test Counter Bear", "Test Revealer", "Test Peeker",
          "Test Goblin", "Test Salvation", "Test Rebuilder", "Test Confession", "Test Exiler"}) {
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

    /// Resolves @p spellName, which mills three cards of player 1 and draws a card for each land among them.
    void expectDrawPerMilledLand(const char *spellName)
    {
        ASSERT_TRUE(moveOneFromDeck(players[1], "Mountain", ZoneNames::GRAVE)); // an old land: not milled by this
        // Two lands and a creature on top of the library.
        for (const char *name : {"Mountain", "Mountain", "Test Bear"}) {
            ASSERT_TRUE(moveOneFromDeck(players[1], name, ZoneNames::DECK));
        }
        int lands = 0;
        for (int i = 0; i < 3; ++i) {
            lands +=
                zone(players[1], ZoneNames::DECK)->getCards().at(i)->getName() == QLatin1String("Mountain") ? 1 : 0;
        }
        ASSERT_GE(lands, 1);
        Server_Card *spell = put(players[0], spellName, ZoneNames::STACK);
        ASSERT_TRUE(spell);
        ASSERT_EQ(arrowAtPlayer(players[0], spell, players[1]), Response::RespOk);
        const int before = handSize(players[0]);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
        EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 4);
        EXPECT_EQ(handSize(players[0]), before + lands);
    }

    /// Moves @p card from the battlefield to its owner's graveyard.
    static Server_Card *bury(Server_Player *player, Server_Card *card)
    {
        if (!card) {
            return nullptr;
        }
        const QList<Server_Card *> before = zone(player, ZoneNames::GRAVE)->getCards();
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::TABLE), {&move}, zone(player, ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
        for (Server_Card *moved : zone(player, ZoneNames::GRAVE)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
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
    Response::ResponseCode
    activate(Server_Player *player, Server_Card *card, const std::string &key, Server_Card **token = nullptr)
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
TEST_F(T8468CountsOverHandsLibrariesAndRememberedPerTest, RevealedTargetHandCountsItsMatchingCards)
{
    startGame();
    ASSERT_TRUE(moveOneFromDeck(players[1], "Mountain", ZoneNames::HAND));
    ASSERT_TRUE(moveOneFromDeck(players[1], "Mountain", ZoneNames::HAND));
    ASSERT_TRUE(moveOneFromDeck(players[1], "Test Goblin", ZoneNames::HAND));
    ASSERT_TRUE(moveOneFromDeck(players[1], "Test Bear", ZoneNames::HAND));
    int counted = 0; // Mountains and red cards
    for (const Server_Card *card : zone(players[1], ZoneNames::HAND)->getCards()) {
        counted +=
            card->getName() == QLatin1String("Mountain") || card->getName() == QLatin1String("Test Goblin") ? 1 : 0;
    }
    ASSERT_GE(counted, 3);
    ASSERT_LT(counted, handSize(players[1])) << "the hand holds other cards too";
    Server_Card *spell = put(players[0], "Test Revealer", ZoneNames::STACK);
    ASSERT_TRUE(spell);
    ASSERT_EQ(arrowAtPlayer(players[0], spell, players[1]), Response::RespOk);
    const int before = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), before + counted);
}

// Without the reveal the target's hand contents are hidden: the count stays manual and nothing is drawn.
TEST_F(T8468CountsOverHandsLibrariesAndRememberedPerTest, UnrevealedTargetHandIsNotCounted)
{
    startGame();
    ASSERT_TRUE(moveOneFromDeck(players[1], "Mountain", ZoneNames::HAND));
    Server_Card *spell = put(players[0], "Test Peeker", ZoneNames::STACK);
    ASSERT_TRUE(spell);
    ASSERT_EQ(arrowAtPlayer(players[0], spell, players[1]), Response::RespOk);
    const int before = handSize(players[0]);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(handSize(players[0]), before);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(spell)) << "left to the player";
    EXPECT_FALSE(noticeText(ges).isEmpty()) << "the player is told";
}

// #2758: the returned permanents are counted once they are on the battlefield, not while they are still in graveyards.
TEST_F(T8468CountsOverHandsLibrariesAndRememberedPerTest, ReturnedPermanentsCountTheirControllers)
{
    startGame();
    Server_Card *mine = bury(players[0], put(players[0], "Test Bear"));
    Server_Card *second = bury(players[1], put(players[1], "Test Bear"));
    Server_Card *third = bury(players[2], put(players[2], "Test Bear"));
    Server_Card *spell = put(players[0], "Test Salvation", ZoneNames::STACK);
    ASSERT_TRUE(mine && second && third && spell);
    for (Server_Card *target : {mine, second, third}) {
        ASSERT_EQ(arrow(players[0], spell, target), Response::RespOk);
    }
    const int before = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    for (Server_Player *player : players) {
        EXPECT_EQ(zone(player, ZoneNames::TABLE)->getCards().size(), 1);
    }
    EXPECT_EQ(handSize(players[0]), before + 2) << "two opponents control a returned permanent";
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), before);
    for (Server_Player *player : players) {
        EXPECT_TRUE(zone(player, ZoneNames::TABLE)->getCards().isEmpty());
    }
}

// Two permanents of one opponent count that opponent once, and permanents that were not returned don't count.
TEST_F(T8468CountsOverHandsLibrariesAndRememberedPerTest, OneOpponentWithTwoReturnedPermanentsCountsOnce)
{
    startGame();
    ASSERT_TRUE(put(players[2], "Test Bear"));
    Server_Card *first = bury(players[1], put(players[1], "Test Bear"));
    Server_Card *second = bury(players[1], put(players[1], "Test Bear"));
    Server_Card *spell = put(players[0], "Test Salvation", ZoneNames::STACK);
    ASSERT_TRUE(first && second && spell);
    ASSERT_EQ(arrow(players[0], spell, first), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, second), Response::RespOk);
    const int before = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_EQ(handSize(players[0]), before + 1);
}

// The same for milled cards: they are counted in the graveyard, after the mill.
TEST_F(T8468CountsOverHandsLibrariesAndRememberedPerTest, MilledCardsAreCountedWhereTheyLanded)
{
    startGame();
    expectDrawPerMilledLand("Test Rebuilder");
}

// `Remembered$Valid Land.inZoneGraveyard` (Coerced Confession, Dread Summons) asks where each remembered card is.
TEST_F(T8468CountsOverHandsLibrariesAndRememberedPerTest, RememberedCardsAreAskedForTheirZoneAfterTheMill)
{
    startGame();
    expectDrawPerMilledLand("Test Confession");
}

// T8-651: a Dig that takes everything exiles its cards, then the draw counts the exiled lands.
TEST_F(T8468CountsOverHandsLibrariesAndRememberedPerTest, ExiledCardsOfADigAreCountedWhereTheyLanded)
{
    startGame();
    for (const char *name : {"Mountain", "Mountain", "Test Bear"}) {
        ASSERT_TRUE(moveOneFromDeck(players[0], name, ZoneNames::DECK));
    }
    int lands = 0;
    for (int i = 0; i < 3; ++i) {
        lands += zone(players[0], ZoneNames::DECK)->getCards().at(i)->getName() == QLatin1String("Mountain") ? 1 : 0;
    }
    ASSERT_GE(lands, 1);
    Server_Card *spell = put(players[0], "Test Exiler", ZoneNames::STACK);
    ASSERT_TRUE(spell);
    const int before = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 3);
    EXPECT_EQ(handSize(players[0]), before + lands);
}

// #2758: which chains the server says it can run.
TEST(RememberedCountsAfterAMove, OnlyAChainTheResolverCanPauseIsAccepted)
{
    const auto reasons = [](const char *count, const char *first, const char *second) {
        rules::CardFace face;
        face.svars.insert(QStringLiteral("X"), QString::fromLatin1(count));
        face.svars.insert(QStringLiteral("Next"), QString::fromLatin1(second));
        return rules::checkAbilityChain(face, rules::ScriptAbility::parse(QString::fromLatin1(first)))
            .join(QLatin1Char(','))
            .toStdString();
    };
    const char *mill = "SP$ Mill | NumCards$ 3 | RememberMilled$ True | SubAbility$ Next";
    const char *dig = "SP$ Dig | DigNum$ 4 | ChangeNum$ 1 | DestinationZone2$ Graveyard | NoReveal$ True | "
                      "RememberMovedToZone$ 2 | SubAbility$ Next";
    const char *inGrave = "Count$ValidGraveyard Creature.IsRemembered";
    EXPECT_EQ(reasons(inGrave, mill, "DB$ GainLife | LifeAmount$ X"), "");
    EXPECT_EQ(reasons(inGrave, mill, "DB$ Token | TokenScript$ w_1_1_soldier | TokenAmount$ X"), "");
    // T8-651: the resolver pauses behind a Dig (Discerning Taste, Dihada's -3) and counts once the cards have moved.
    EXPECT_EQ(reasons(inGrave, dig, "DB$ GainLife | LifeAmount$ X"), "");
    EXPECT_EQ(reasons(inGrave, dig, "DB$ GainLife | LifeAmount$ 3 | ConditionCheckSVar$ X"), "");
    EXPECT_EQ(reasons("Remembered$Valid Creature.inZoneGraveyard", mill, "DB$ GainLife | LifeAmount$ X"), "");
    EXPECT_EQ(reasons("Remembered$Valid Creature.inZoneGraveyard", dig, "DB$ GainLife | LifeAmount$ X"), "");
    // Recorded moves don't know which cards are remembered (Werewolf Ransacker).
    EXPECT_EQ(reasons("Count$ThisTurnEntered_Graveyard_from_Battlefield_Artifact.IsRemembered",
                      "SP$ Destroy | ValidTgts$ Artifact | RememberTargets$ True | SubAbility$ Next",
                      "DB$ GainLife | LifeAmount$ 3 | ConditionCheckSVar$ X"),
              "count:ThisTurnEntered");
    // The size of the remembered list doesn't depend on where the cards are.
    EXPECT_EQ(reasons("Remembered$Amount", dig, "DB$ GainLife | LifeAmount$ X"), "");
    // Ellywick Tumblestrum's -2: the picked card is not in the hand yet, so the condition stays manual.
    EXPECT_EQ(reasons("Count$ValidHand Creature.Legendary+IsRemembered",
                      "AB$ Dig | DigNum$ 6 | ChangeNum$ 1 | Optional$ True | ChangeValid$ Creature | "
                      "RememberChanged$ True | RestRandomOrder$ True | SubAbility$ Next",
                      "DB$ GainLife | Defined$ You | LifeAmount$ 3 | ConditionCheckSVar$ X"),
              "count:ValidHand");
    // Only a revealed hand can be looked into.
    const char *hand = "Count$ValidHand Mountain.TargetedPlayerCtrl,Card.TargetedPlayerCtrl+Red";
    EXPECT_EQ(reasons(hand, "SP$ RevealHand | ValidTgts$ Opponent | SubAbility$ Next", "DB$ Draw | NumCards$ X"), "");
    EXPECT_EQ(reasons(hand, "SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ Next", "DB$ Draw | NumCards$ X"),
              "count:ValidHand");
}

} // namespace
