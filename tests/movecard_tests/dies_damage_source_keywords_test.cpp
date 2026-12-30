/** @file dies_damage_source_keywords_test.cpp
 *  @brief DAMAGE-SOURCE-LKI: a damage ability whose source has left the battlefield uses the keywords the source
 *         last had there (CR 113.7a / 608.2h / 702.2e / 702.15c), for a source already gone when its dies trigger is
 *         offered, a token that ceased to exist, and a source that left and came back as a new object.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

const char *kScripts[][2] = {
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // A printed Deathtouch+Lifelink card whose own dies trigger deals damage, for the unknown-keyword guard.
    {"leech", "Name:Test Dies Leech\nManaCost:R\nTypes:Creature Leech\nPT:1/1\nK:Deathtouch\nK:Lifelink\n"
              "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
              "Execute$ TrigDmg | TriggerDescription$ When CARDNAME dies, it deals 1 damage to any target.\n"
              "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 1\n"},
    // Twinshot Sniper's channel shape: activated from the hand, discards itself and deals damage.
    {"channeler", "Name:Test Channeler\nManaCost:1 R\nTypes:Creature Goblin\nPT:1/1\n"
                  "A:AB$ DealDamage | Cost$ Discard<1/CARDNAME> | ActivationZone$ Hand | ValidTgts$ Creature | "
                  "NumDmg$ 2\n"},
};

const char *kDevilTokenScript =
    "Name:Devil Token\nManaCost:no cost\nColors:red\nTypes:Creature Devil\nPT:1/1\n"
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
    "Execute$ DevilTrigDamage | TriggerDescription$ When this creature dies, it deals 1 damage to any target.\n"
    "SVar:DevilTrigDamage:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 1\n";

/// Real Forge scripts (FORGE_CARDSFOLDER), by file; the tests skip when it is unset.
const char *kRealCards[][2] = {
    {"g/goblin_arsonist.txt", "Goblin Arsonist"}, {"b/basilisk_collar.txt", "Basilisk Collar"},
    {"p/plague_spitter.txt", "Plague Spitter"},   {"g/goblin_sharpshooter.txt", "Goblin Sharpshooter"},
    {"e/ephemerate.txt", "Ephemerate"},
};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        for (const char *name : {"Test Golem", "Test Bear", "Test Dies Leech", "Test Channeler"}) {
            deck.addCard(name, "main");
        }
        for (const auto &real : kRealCards) {
            if (!realScript(real[0]).isEmpty()) {
                deck.addCard(real[1], "main");
            }
        }
    }
    return deck.writeToString_Native().toStdString();
}

class DiesDamageSourceKeywordsTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addTokenScript("r_1_1_devil_burn", kDevilTokenScript);
        server.library.addScript("r_1_1_devil_burn", kDevilTokenScript); // the trigger lookup goes by card name
        for (const auto &real : kRealCards) {
            if (const QString text = realScript(real[0]); !text.isEmpty()) {
                server.library.addScript(real[0], text);
            }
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
    }

    bool haveReal() const
    {
        for (const auto &real : kRealCards) {
            if (realScript(real[0]).isEmpty()) {
                return false;
            }
        }
        return true;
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

    static int count(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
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

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const Event_GameLogNotice &notice : noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED)) {
            return QString::fromStdString(notice.reason());
        }
        return {};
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

    /// Sends @p card between zones with a client's Command_MoveCard, so triggers are offered like in play.
    void move(Server_Player *player, Server_Card *card, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    static Server_Card *offer(Server_Player *player, const QString &name = {})
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility() && (name.isEmpty() || card->getName() == name)) {
                return card;
            }
        }
        return nullptr;
    }

    static void declineOtherOffers(Server_Player *player, const Server_Card *keep)
    {
        for (Server_Card *card : QList<Server_Card *>(zone(player, ZoneNames::STACK)->getCards())) {
            if (!card->isOfferedTrigger() || card == keep) {
                continue;
            }
            GameCommand command;
            auto *cmd = command.MutableExtension(Command_MoveCard::ext);
            cmd->set_start_player_id(player->getPlayerId());
            cmd->set_start_zone(ZoneNames::STACK);
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
            cmd->set_target_player_id(player->getPlayerId());
            cmd->set_target_zone(ZoneNames::GRAVE);
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        }
    }

    static Server_Card *createDevilToken(Server_Player *player, GameEventStorage &ges)
    {
        Command_CreateToken cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_token_script("r_1_1_devil_burn");
        cmd.set_destroy_on_zone_change(true);
        ResponseContainer rc(0);
        const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
        EXPECT_EQ(player->cmdCreateToken(cmd, rc, ges), Response::RespOk);
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (!before.contains(card)) {
                return card;
            }
        }
        return nullptr;
    }

    static Server_Card *activateDamageAbility(Server_Player *player, Server_Card *source, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        for (Server_Card *card : QList<Server_Card *>(zone(player, ZoneNames::STACK)->getCards())) {
            if (card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }
};

} // namespace

TEST_F(DiesDamageSourceKeywordsTest, ArsonistWithCollarDealsDeathtouchAndLifelinkAndUndoRestores)
{
    if (!haveReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Player *p = players[0];
    Server_Player *opponent = players[1];
    Server_Card *arsonist = put(p, "Goblin Arsonist");
    Server_Card *collar = put(p, "Basilisk Collar");
    ASSERT_NE(arsonist, nullptr);
    ASSERT_NE(collar, nullptr);
    collar->setParentCard(arsonist);
    Server_Card *golem = put(opponent, "Test Golem");
    ASSERT_NE(golem, nullptr);
    const int before = life(p);
    move(p, arsonist, ZoneNames::GRAVE);
    Server_Card *trigger = offer(p, "Goblin Arsonist");
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(p, trigger, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(opponent, ZoneNames::GRAVE, "Test Golem"), 1) << "deathtouch made 1 damage lethal to the 4/4";
    EXPECT_EQ(life(p), before + 1) << "lifelink gained 1 for the damage";
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(count(opponent, ZoneNames::TABLE, "Test Golem"), 1);
    EXPECT_EQ(count(opponent, ZoneNames::GRAVE, "Test Golem"), 0);
    EXPECT_EQ(life(p), before);
}

TEST_F(DiesDamageSourceKeywordsTest, ArsonistWithoutCollarDealsOnlyOneDamage)
{
    if (!haveReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Player *p = players[0];
    Server_Player *opponent = players[1];
    Server_Card *arsonist = put(p, "Goblin Arsonist");
    Server_Card *golem = put(opponent, "Test Golem");
    ASSERT_NE(arsonist, nullptr);
    ASSERT_NE(golem, nullptr);
    const int before = life(p);
    move(p, arsonist, ZoneNames::GRAVE);
    Server_Card *trigger = offer(p, "Goblin Arsonist");
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(p, trigger, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(opponent, ZoneNames::TABLE, "Test Golem"), 1);
    EXPECT_EQ(golem->getDamage(), 1);
    EXPECT_EQ(life(p), before);
}

TEST_F(DiesDamageSourceKeywordsTest, SpitterWithCollarKillsEveryCreatureAndGainsLifeForTheTotal)
{
    if (!haveReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Player *p = players[0];
    Server_Player *opponent = players[1];
    Server_Card *spitter = put(p, "Plague Spitter");
    Server_Card *collar = put(p, "Basilisk Collar");
    ASSERT_NE(spitter, nullptr);
    ASSERT_NE(collar, nullptr);
    collar->setParentCard(spitter);
    ASSERT_NE(put(opponent, "Test Golem"), nullptr);
    ASSERT_NE(put(opponent, "Test Bear"), nullptr);
    const int mine = life(p);
    const int theirs = life(opponent);
    move(p, spitter, ZoneNames::GRAVE);
    Server_Card *trigger = offer(p, "Plague Spitter");
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(opponent, ZoneNames::TABLE, "Test Golem"), 0);
    EXPECT_EQ(count(opponent, ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(opponent, ZoneNames::GRAVE, "Test Golem"), 1);
    EXPECT_EQ(count(opponent, ZoneNames::GRAVE, "Test Bear"), 1);
    // 2 creatures and 2 players took 1 damage each: 4 life gained, 1 lost to its own DamageAll.
    EXPECT_EQ(life(p), mine + 3);
    EXPECT_EQ(life(opponent), theirs - 1);
}

TEST_F(DiesDamageSourceKeywordsTest, DevilTokenWithCollarUsesItsLastKnownKeywords)
{
    if (!haveReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Player *p = players[0];
    Server_Player *opponent = players[1];
    Server_Card *collar = put(p, "Basilisk Collar");
    ASSERT_NE(collar, nullptr);
    GameEventStorage createGes;
    Server_Card *devil = createDevilToken(p, createGes);
    ASSERT_NE(devil, nullptr);
    collar->setParentCard(devil);
    Server_Card *golem = put(opponent, "Test Golem");
    ASSERT_NE(golem, nullptr);
    const int before = life(p);
    move(p, devil, ZoneNames::GRAVE);
    EXPECT_EQ(count(p, ZoneNames::GRAVE, "Devil Token"), 0) << "the token ceased to exist";
    Server_Card *trigger = offer(p, "Devil Token");
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(p, trigger, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(opponent, ZoneNames::GRAVE, "Test Golem"), 1);
    EXPECT_EQ(life(p), before + 1);
}

TEST_F(DiesDamageSourceKeywordsTest, SharpshooterBlinkedInResponseKeepsTheOldObjectsKeywords)
{
    if (!haveReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Player *p = players[0];
    Server_Player *opponent = players[1];
    Server_Card *shooter = put(p, "Goblin Sharpshooter");
    Server_Card *collar = put(p, "Basilisk Collar");
    ASSERT_NE(shooter, nullptr);
    ASSERT_NE(collar, nullptr);
    collar->setParentCard(shooter);
    Server_Card *golem = put(opponent, "Test Golem");
    ASSERT_NE(golem, nullptr);
    const int before = life(p);
    const int firstObjectZoneChanges = shooter->getZoneChanges();
    GameEventStorage actGes;
    Server_Card *ability = activateDamageAbility(p, shooter, actGes);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrow(p, ability, golem), Response::RespOk);
    Server_Card *ephemerate = put(p, "Ephemerate", ZoneNames::STACK);
    ASSERT_EQ(arrow(p, ephemerate, shooter), Response::RespOk);
    GameEventStorage blinkGes;
    ASSERT_EQ(resolve(p, ephemerate, blinkGes), Response::RespOk) << refusalOf(blinkGes).toStdString();
    ASSERT_EQ(count(p, ZoneNames::TABLE, "Goblin Sharpshooter"), 1);
    ASSERT_GT(shooter->getZoneChanges(), firstObjectZoneChanges);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(opponent, ZoneNames::GRAVE, "Test Golem"), 1);
    EXPECT_EQ(life(p), before + 1);
}

TEST_F(DiesDamageSourceKeywordsTest, SharpshooterBlinkedThenNewObjectLeavesKeepsTheOldKeywords)
{
    if (!haveReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Player *p = players[0];
    Server_Player *opponent = players[1];
    Server_Card *shooter = put(p, "Goblin Sharpshooter");
    Server_Card *collar = put(p, "Basilisk Collar");
    ASSERT_NE(shooter, nullptr);
    ASSERT_NE(collar, nullptr);
    collar->setParentCard(shooter);
    Server_Card *golem = put(opponent, "Test Golem");
    ASSERT_NE(golem, nullptr);
    const int before = life(p);
    const int firstObjectZoneChanges = shooter->getZoneChanges();
    GameEventStorage actGes;
    Server_Card *ability = activateDamageAbility(p, shooter, actGes);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrow(p, ability, golem), Response::RespOk);
    Server_Card *ephemerate = put(p, "Ephemerate", ZoneNames::STACK);
    ASSERT_EQ(arrow(p, ephemerate, shooter), Response::RespOk);
    GameEventStorage blinkGes;
    ASSERT_EQ(resolve(p, ephemerate, blinkGes), Response::RespOk) << refusalOf(blinkGes).toStdString();
    ASSERT_GT(shooter->getZoneChanges(), firstObjectZoneChanges);
    ASSERT_EQ(count(p, ZoneNames::TABLE, "Goblin Sharpshooter"), 1);
    // The returned object (without the Collar) also leaves before the old object's ability resolves.
    move(p, shooter, ZoneNames::GRAVE);
    declineOtherOffers(p, ability);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(opponent, ZoneNames::GRAVE, "Test Golem"), 1);
    EXPECT_EQ(life(p), before + 1);
}

TEST_F(DiesDamageSourceKeywordsTest, ChannelAbilityFromHandDealsItsDamageAsItsCard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opponent = players[1];
    Server_Card *channeler = put(p, "Test Channeler", ZoneNames::HAND);
    Server_Card *golem = put(opponent, "Test Golem");
    ASSERT_NE(channeler, nullptr);
    ASSERT_NE(golem, nullptr);
    Command_ActivateAbility act;
    act.set_card_id(channeler->getId());
    act.set_zone(ZoneNames::HAND);
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage activateGes;
    ASSERT_EQ(p->cmdActivateAbility(act, rc, activateGes), Response::RespOk);
    Server_Card *ability = zone(p, ZoneNames::STACK)->getCards().last();
    ASSERT_NE(ability, nullptr);
    ASSERT_TRUE(ability->isOfferedAbility());
    Command_PayCost pay;
    pay.set_card_id(ability->getId());
    ResponseContainer payRc(0);
    GameEventStorage payGes;
    ASSERT_EQ(p->cmdPayCost(pay, payRc, payGes), Response::RespOk);
    ASSERT_EQ(channeler->getZone() ? channeler->getZone()->getName() : QString(), QString(ZoneNames::GRAVE));
    ASSERT_EQ(arrow(p, ability, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(golem->getDamage(), 2);
}

TEST_F(DiesDamageSourceKeywordsTest, DepartedSourceWithUnknownKeywordsIsRefusedNotReadAsPrinted)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opponent = players[1];
    Server_Card *leech = put(p, "Test Dies Leech");
    Server_Card *golem = put(opponent, "Test Golem");
    ASSERT_NE(leech, nullptr);
    ASSERT_NE(golem, nullptr);
    const int before = life(p);
    move(p, leech, ZoneNames::GRAVE);
    Server_Card *trigger = offer(p, "Test Dies Leech");
    ASSERT_NE(trigger, nullptr);
    TriggerEventRecord record = trigger->getOfferedEvent();
    ASSERT_TRUE(record.departedCard.has_value());
    record.departedCard->facts.keywordsKnown = false;
    record.departedCard->facts.keywords.clear();
    if (record.cardLki) {
        record.cardLki->keywordsKnown = false;
        record.cardLki->keywords.clear();
    }
    trigger->setOfferedEvent(record);
    ASSERT_EQ(arrow(p, trigger, golem), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(p, trigger, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("resolve it by hand")) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(opponent, ZoneNames::TABLE, "Test Golem"), 1);
    EXPECT_EQ(golem->getDamage(), 0) << "no damage from printed keywords";
    EXPECT_EQ(life(p), before) << "no printed Lifelink";
}

TEST_F(DiesDamageSourceKeywordsTest, DepartedSourceWithNoRecordedFactsIsRefusedNotReadAsPrinted)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opponent = players[1];
    Server_Card *leech = put(p, "Test Dies Leech");
    Server_Card *golem = put(opponent, "Test Golem");
    ASSERT_NE(leech, nullptr);
    ASSERT_NE(golem, nullptr);
    const int before = life(p);
    move(p, leech, ZoneNames::GRAVE);
    Server_Card *trigger = offer(p, "Test Dies Leech");
    ASSERT_NE(trigger, nullptr);
    TriggerEventRecord record = trigger->getOfferedEvent();
    ASSERT_TRUE(record.cardIsSource);
    record.departedCard.reset();
    record.cardLki.reset();
    trigger->setOfferedEvent(record);
    ASSERT_EQ(arrow(p, trigger, golem), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(p, trigger, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("resolve it by hand")) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(opponent, ZoneNames::TABLE, "Test Golem"), 1);
    EXPECT_EQ(golem->getDamage(), 0) << "no damage from printed keywords";
    EXPECT_EQ(life(p), before) << "no printed Lifelink";
}
