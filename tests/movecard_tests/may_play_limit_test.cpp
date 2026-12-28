/** @file may_play_limit_test.cpp
 *  @brief MayPlayLimit$ 1 on an Effect: one cast among the remembered exiled cards. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QFile>
#include <QProcessEnvironment>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_play_state.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/land_play_static.h>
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

const char *kScripts[][2] = {
    {"forage",
     "Name:Test Forage\nManaCost:1 R\nTypes:Sorcery\nA:SP$ Dig | Defined$ You | DigNum$ 3 | ChangeNum$ All | "
     "DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay | RememberObjects$ Remembered | ForgetOnMoved$ Exile "
     "| SubAbility$ DBCleanup\n"
     "SVar:STPlay:Mode$ Continuous | AffectedZone$ Exile,Stack | Affected$ Card.IsRemembered+Artifact+nonLand "
     "| MayPlay$ True | MayPlayLimit$ 1\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"gather_two",
     "Name:Test Gather Two\nManaCost:1 U\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | "
     "Hidden$ True | ChangeType$ Artifact.YouOwn | ChangeNum$ 4 | Mandatory$ True | RememberChanged$ True | "
     "SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay | RememberObjects$ Remembered | ForgetOnMoved$ Exile\n"
     "SVar:STPlay:Mode$ Continuous | AffectedZone$ Exile | Affected$ Card.IsRemembered+Artifact | MayPlay$ True | "
     "MayPlayLimit$ 2\n"},
    {"tax", "Name:Test Tax\nManaCost:1 U\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | "
            "Hidden$ True | ChangeType$ Artifact.YouOwn | ChangeNum$ 1 | Mandatory$ True | RememberChanged$ True | "
            "SubAbility$ DBEffect\n"
            "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay,STRaise | RememberObjects$ Remembered "
            "| ForgetOnMoved$ Exile\n"
            "SVar:STPlay:Mode$ Continuous | AffectedZone$ Exile | Affected$ Card.IsRemembered | MayPlay$ True\n"
            "SVar:STRaise:Mode$ RaiseCost | ValidCard$ Card.IsRemembered+CastSa Spell.MayPlaySource | "
            "AffectedZone$ Exile | Type$ Spell | Amount$ 2\n"},
    {"prowler", "Name:Test Prowler\nManaCost:1 G\nTypes:Creature Wolf\nPT:3/4\n"
                "S:Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Amount$ AffectedX | Activator$ You\n"
                "SVar:AffectedX:Count$TypesSharedWith ValidExile Card.ExiledWithSource\n"},
    {"typer", "Name:Test Typer\nManaCost:2\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Artifact.YouCtrl | AddType$ Creature\n"},
    {"bear", "Name:Test Bear\nManaCost:2 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"keeper",
     "Name:Test Keeper\nManaCost:2\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard | MayPlay$ True | MayPlayLimit$ 2\n"},
    {"freegrant", "Name:Test Free Grant\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Effect | StaticAbilities$ STPlay\n"
                  "SVar:STPlay:Mode$ Continuous | AffectedZone$ Exile | Affected$ Card.YouOwn | MayPlay$ True | "
                  "MayPlayWithoutManaCost$ True\n"},
    {"altowner", "Name:Test Alt Owner\nManaCost:2\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard | MayPlay$ True | "
                 "MayPlayAltManaCost$ 1 U | MayPlayPlayer$ ActivePlayer\n"},
    {"forge_tyrant",
     "Name:Test Tyrant\nManaCost:R\nTypes:Sorcery\nA:SP$ Dig | Defined$ You | DigNum$ 3 | ChangeNum$ All | "
     "DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay,STAffinity | RememberObjects$ Remembered "
     "| ForgetOnMoved$ Exile\n"
     "SVar:STPlay:Mode$ Continuous | AffectedZone$ Exile,Stack | Affected$ Card.IsRemembered+Artifact+nonLand "
     "| MayPlay$ True | MayPlayLimit$ 1\n"
     "SVar:STAffinity:Mode$ Continuous | AffectedZone$ Stack | AddKeyword$ Affinity:Artifact "
     "| Affected$ Card.CastSa Spell.MayPlaySource\n"},
    {"trinket", "Name:Test Trinket\nManaCost:1\nTypes:Artifact\n"},
};

/// No real Forge scripts are read here.
const char *kForgeCards[][2] = {
    {"a/act_on_impulse.txt", "Act on Impulse"},
    {"c/chiss_goria_forge_tyrant.txt", "Chiss-Goria, Forge Tyrant"},
};

bool loadForgeScript(rules::CardScriptLibrary &library, const char *relative)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
    QFile file(QDir(folder).filePath(QString::fromLatin1(relative)));
    if (folder.isEmpty() || !file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    library.addScript(QString::fromLatin1(relative), QString::fromUtf8(file.readAll()));
    return true;
}

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Forage", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Trinket", "main");
    }
    deck.addCard("Test Tyrant", "main");
    return deck.writeToString_Native().toStdString();
}

/// The deck of the limit tests: the limited statics, an effect that exiles from the graveyard, and cards to play.
std::string makeLimitDeck()
{
    DeckList deck;
    for (const char *name : {"Test Gather Two", "Test Tax", "Test Prowler", "Test Typer", "Test Keeper",
                             "Test Free Grant", "Test Alt Owner"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Trinket", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

} // namespace

class MayPlayLimitTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    bool forgeLoaded = false;

    QList<serverrules::PlayPermission> permissions(int playerId)
    {
        return serverrules::playPermissionsOf(game, server.library, playerId);
    }

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        forgeLoaded = true;
        for (const auto &forge : kForgeCards) {
            forgeLoaded = loadForgeScript(server.library, forge[0]) && forgeLoaded;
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
        startGameWith(makeDeck());
    }

    void startGameWith(const std::string &deckText)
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
            cmd.set_deck(deckText);
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Server_Player *playerById(int id) const
    {
        for (Server_Player *p : players) {
            if (p && p->getPlayerId() == id) {
                return p;
            }
        }
        return nullptr;
    }
};

namespace
{
void moveFromExile(Server_Player *player, Server_Card *card, const char *zone)
{
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage ges;
    EXPECT_EQ(player->moveCard(ges, player->getZones().value(ZoneNames::EXILE), {&move}, player->getZones().value(zone),
                               0, 0),
              Response::RespOk);
}

std::string costOf(Server_Player *player, const Server_Card *spell)
{
    Command_PayCost cmd;
    cmd.set_card_id(spell->getId());
    cmd.set_preview(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(player->cmdPayCost(cmd, rc, ges), Response::RespOk);
    const auto *response = dynamic_cast<const Response_PayCost *>(rc.getResponseExtension());
    return response ? response->cost() : std::string("no response");
}
} // namespace

TEST_F(MayPlayLimitTest, CastingOneOfTheExiledCardsSpendsTheOthers)
{
    startGame();
    const int me = players[0]->getPlayerId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Forage", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    ASSERT_EQ(permissions(me).size(), 3);
    const QList<Server_Card *> exiled = players[0]->getZones().value(ZoneNames::EXILE)->getCards();
    ASSERT_EQ(exiled.size(), 3);

    // Leaving exile any other way is not the one cast: only that card's permission goes.
    moveFromExile(players[0], exiled[0], ZoneNames::GRAVE);
    EXPECT_EQ(permissions(me).size(), 2);

    moveFromExile(players[0], exiled[1], ZoneNames::STACK);
    EXPECT_TRUE(permissions(me).isEmpty());
    EXPECT_TRUE(game->getPlayBook().all().isEmpty());
}

TEST_F(MayPlayLimitTest, UndoTakesBackTheLimitedPermissions)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Forage", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getPlayBook().all().isEmpty());
}

TEST_F(MayPlayLimitTest, ASpellCastThroughThePermissionHasAffinity)
{
    startGame();
    put(players[0], "Test Trinket", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Tyrant", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    // A copy cast from elsewhere has no affinity.
    EXPECT_EQ(costOf(players[0], put(players[0], "Test Trinket", ZoneNames::STACK)), "1");

    Server_Card *exiled = players[0]->getZones().value(ZoneNames::EXILE)->getCards().first();
    moveFromExile(players[0], exiled, ZoneNames::STACK);
    EXPECT_EQ(costOf(players[0], exiled), "0");
}

TEST_F(MayPlayLimitTest, UndoTakesBackTheCastAffinity)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Tyrant", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_FALSE(game->getPlayBook().allCastKeywords().isEmpty());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getPlayBook().allCastKeywords().isEmpty());
}

TEST_F(MayPlayLimitTest, TheRealScriptWithACastAffinityIsSupported)
{
    if (!forgeLoaded) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const auto found = server.library.find("Chiss-Goria, Forge Tyrant");
    ASSERT_TRUE(found);
    for (const auto &ability : rules::checkSupport(found.script->faces.first()).abilities) {
        EXPECT_TRUE(ability.reasons.isEmpty()) << ability.reasons.join(' ').toStdString();
    }
}

namespace
{
void moveFrom(Server_Player *player, const char *from, Server_Card *card, const char *to)
{
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage ges;
    EXPECT_EQ(player->moveCard(ges, player->getZones().value(from), {&move}, player->getZones().value(to), 0, 0),
              Response::RespOk);
}
} // namespace

// LIVE-LIMIT: MayPlayLimit$ 2 on a permanent's own static is a budget of two plays, not one. The third card is
// hidden once both are spent, and the next turn gives the budget back.
TEST_F(MayPlayLimitTest, LimitOfTwoOffersTwoPlaysThenStopsUntilTheNextTurn)
{
    startGameWith(makeLimitDeck());
    Server_Player *p = players[0];
    const int me = p->getPlayerId();
    put(p, "Test Keeper", ZoneNames::TABLE);
    Server_Card *a = put(p, "Test Trinket", ZoneNames::GRAVE);
    Server_Card *b = put(p, "Test Trinket", ZoneNames::GRAVE);
    Server_Card *c = put(p, "Test Trinket", ZoneNames::GRAVE);

    auto perms = permissions(me);
    ASSERT_EQ(perms.size(), 3);
    const int group = perms.first().limitGroup;
    EXPECT_GT(group, 0);
    for (const auto &perm : perms) {
        EXPECT_EQ(perm.limitGroup, group) << "one static line, one group";
    }

    moveFrom(p, ZoneNames::GRAVE, a, ZoneNames::TABLE);
    EXPECT_EQ(permissions(me).size(), 2) << "one of two spent: the rest are still offered";
    moveFrom(p, ZoneNames::GRAVE, b, ZoneNames::TABLE);
    EXPECT_TRUE(permissions(me).isEmpty()) << "both plays spent: the third card is hidden";

    ASSERT_EQ(nextTurn(playerById(game->getActivePlayer())), Response::RespOk);
    const auto after = permissions(me);
    ASSERT_EQ(after.size(), 1) << "a new turn resets the budget";
    EXPECT_EQ(after.first().cardId, c->getId());
}

// LIVE-LIMIT: a card that was played and came back (a resolved spell, a destroyed permanent) stays spent for the
// turn. Only a cast actually taken back gives its slot to the group again, and the next turn starts over.
TEST_F(MayPlayLimitTest, APlayedCardThatComesBackStaysSpent)
{
    startGameWith(makeLimitDeck());
    Server_Player *p = players[0];
    const int me = p->getPlayerId();
    put(p, "Test Keeper", ZoneNames::TABLE);
    Server_Card *a = put(p, "Test Trinket", ZoneNames::GRAVE);
    put(p, "Test Trinket", ZoneNames::GRAVE);
    put(p, "Test Trinket", ZoneNames::GRAVE);
    ASSERT_EQ(permissions(me).size(), 3);

    moveFrom(p, ZoneNames::GRAVE, a, ZoneNames::TABLE);
    ASSERT_EQ(permissions(me).size(), 2);
    moveFrom(p, ZoneNames::TABLE, a, ZoneNames::GRAVE);
    EXPECT_EQ(permissions(me).size(), 2) << "a played card that returns is not offered again this turn";

    ASSERT_EQ(nextTurn(playerById(game->getActivePlayer())), Response::RespOk);
    EXPECT_EQ(permissions(me).size(), 3) << "the next turn gives the budget back";
}

// LIVE-LIMIT: the reported repro. Test Keeper offers cards from the graveyard; a sorcery cast from there and
// resolved back to the graveyard must not be offered again in the same turn.
TEST_F(MayPlayLimitTest, ACastSorceryThatResolvesBackToTheGraveyardIsNotOfferedAgain)
{
    startGameWith(makeLimitDeck());
    Server_Player *p = players[0];
    const int me = p->getPlayerId();
    put(p, "Test Keeper", ZoneNames::TABLE);
    for (int i = 0; i < 4; ++i) {
        put(p, "Test Trinket", ZoneNames::GRAVE); // what Test Gather Two exiles
    }
    Server_Card *gather = put(p, "Test Gather Two", ZoneNames::GRAVE);
    const auto isOffered = [&](const Server_Card *card) {
        const auto perms = permissions(me);
        return std::any_of(perms.cbegin(), perms.cend(),
                           [card](const serverrules::PlayPermission &perm) { return perm.cardId == card->getId(); });
    };
    ASSERT_TRUE(isOffered(gather));

    moveFrom(p, ZoneNames::GRAVE, gather, ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, gather, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(gather->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_FALSE(isOffered(gather)) << "the played card is spent for the turn";
}

// LIVE-LIMIT: a creature cast from the graveyard and then destroyed is spent too, not offered again.
TEST_F(MayPlayLimitTest, ACreatureCastFromTheGraveyardAndDestroyedIsNotOfferedAgain)
{
    startGameWith(makeLimitDeck());
    Server_Player *p = players[0];
    const int me = p->getPlayerId();
    put(p, "Test Keeper", ZoneNames::TABLE);
    Server_Card *bear = put(p, "Test Bear", ZoneNames::GRAVE);
    const auto isOffered = [&](const Server_Card *card) {
        const auto perms = permissions(me);
        return std::any_of(perms.cbegin(), perms.cend(),
                           [card](const serverrules::PlayPermission &perm) { return perm.cardId == card->getId(); });
    };
    ASSERT_TRUE(isOffered(bear));

    moveFrom(p, ZoneNames::GRAVE, bear, ZoneNames::STACK);
    moveFrom(p, ZoneNames::STACK, bear, ZoneNames::TABLE); // it resolves
    moveFrom(p, ZoneNames::TABLE, bear, ZoneNames::GRAVE); // and is destroyed
    EXPECT_FALSE(isOffered(bear)) << "the played card is spent for the turn";
}

// LIVE-LIMIT: an Effect's `MayPlayLimit$ 2` over remembered exiled cards is also a budget of two.
TEST_F(MayPlayLimitTest, AnEffectsLimitOfTwoAllowsTwoCasts)
{
    startGameWith(makeLimitDeck());
    Server_Player *p = players[0];
    const int me = p->getPlayerId();
    for (int i = 0; i < 4; ++i) {
        put(p, "Test Trinket", ZoneNames::GRAVE);
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, put(p, "Test Gather Two", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    auto perms = permissions(me);
    ASSERT_EQ(perms.size(), 4);
    const int group = perms.first().limitGroup;
    EXPECT_GT(group, 0);
    for (const auto &perm : perms) {
        EXPECT_EQ(perm.limitGroup, group);
    }

    QList<Server_Card *> exiled = p->getZones().value(ZoneNames::EXILE)->getCards();
    ASSERT_EQ(exiled.size(), 4);
    moveFromExile(p, exiled[0], ZoneNames::STACK);
    EXPECT_EQ(permissions(me).size(), 3) << "one of two spent: the rest are still offered";
    moveFromExile(p, exiled[1], ZoneNames::STACK);
    EXPECT_TRUE(permissions(me).isEmpty()) << "both plays spent: the rest is hidden";
}

// MAYPLAY-FREE from an Effect: its own static waives the mana cost of what it lets the player cast.
TEST_F(MayPlayLimitTest, AnEffectsFreePermissionWaivesTheManaCost)
{
    startGameWith(makeLimitDeck());
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Free Grant", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    Server_Card *trinket = put(players[0], "Test Trinket", ZoneNames::EXILE);
    moveFrom(players[0], ZoneNames::EXILE, trinket, ZoneNames::STACK);
    EXPECT_EQ(costOf(players[0], trinket), "0");
}

// A raise on the remembered card cast through the permission (Soul Partition, Zero) is paid on the stack.
TEST_F(MayPlayLimitTest, CastingTheExiledCardThroughItsPermissionCostsMore)
{
    startGameWith(makeLimitDeck());
    Server_Player *p = players[0];
    put(p, "Test Trinket", ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, put(p, "Test Tax", ZoneNames::STACK), ges), Response::RespOk) << refusalOf(ges).toStdString();
    // A copy that was never exiled pays its printed cost.
    EXPECT_EQ(costOf(p, put(p, "Test Trinket", ZoneNames::STACK)), "1");

    Server_Card *exiled = p->getZones().value(ZoneNames::EXILE)->getCards().first();
    // The cast command itself, which notes the permission the card is cast through.
    GameCommand command;
    Command_MoveCard *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(p->getPlayerId());
    move->set_start_zone(ZoneNames::EXILE);
    move->set_target_player_id(p->getPlayerId());
    move->set_target_zone(ZoneNames::STACK);
    move->mutable_cards_to_move()->add_card()->set_card_id(exiled->getId());
    ResponseContainer rc(0);
    GameEventStorage cast;
    ASSERT_EQ(p->processGameCommand(command, rc, cast), Response::RespOk);
    EXPECT_EQ(costOf(p, exiled), "3");
}

// Cemetery Prowler: a spell costs {1} less for each card type it shares with the cards exiled with the source.
TEST_F(MayPlayLimitTest, ASharedTypeWithAnExiledCardReducesTheCost)
{
    startGameWith(makeLimitDeck());
    Server_Player *p = players[0];
    Server_Card *prowler = put(p, "Test Prowler", ZoneNames::TABLE);
    Server_Card *exiled = put(p, "Test Trinket", ZoneNames::EXILE);
    Server_Card *spell = put(p, "Test Trinket", ZoneNames::STACK);
    EXPECT_EQ(costOf(p, spell), "1");

    EffectStatic record;
    record.controllerId = record.sourcePlayerId = p->getPlayerId();
    record.sourceCard = prowler;
    record.sourceCardId = prowler->getId();
    record.sourceZoneChanges = prowler->getZoneChanges();
    record.exiledWith = true;
    record.duration = serverrules::Duration::permanent();
    record.remembered = {
        {exiled, exiled->getId(), QString::fromLatin1(ZoneNames::EXILE), exiled->getZoneChanges(), exiled, true}};
    game->addEffectStatic(record);
    EXPECT_EQ(costOf(p, spell), "0");
    // A type-changing static makes printed types unreliable: the reduction is left to the player.
    put(p, "Test Typer", ZoneNames::TABLE);
    EXPECT_EQ(costOf(p, spell), "1");
}

// MAYPLAY-ALT: a static hosted by another player still prices the cast it permits (`MayPlayPlayer$`).
TEST_F(MayPlayLimitTest, AnotherPlayersAltCostAppliesToTheActivePlayer)
{
    startGameWith(makeLimitDeck());
    Server_Player *active = playerById(game->getActivePlayer());
    Server_Player *other = players[0] == active ? players[1] : players[0];
    put(other, "Test Alt Owner", ZoneNames::TABLE);
    Server_Card *bear = put(active, "Test Bear", ZoneNames::GRAVE);
    moveFrom(active, ZoneNames::GRAVE, bear, ZoneNames::STACK);
    EXPECT_EQ(costOf(active, bear), "1 U"); // its own 2 G would be the cost without the permission
}

int main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
