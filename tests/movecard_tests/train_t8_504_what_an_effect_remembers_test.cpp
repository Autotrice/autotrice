/** @file train_t8_504_what_an_effect_remembers_test.cpp
 *  @brief T8-504: what an Effect remembers. The colour a spell chose (`ChooseColor`) is kept by the Effect it makes
 *         and read by its prevention line (`ValidSource$ Card.ChosenColor`): only that colour's damage is stopped,
 *         the shield ends with the turn and the resolve undoes as one unit. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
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
#include <libcockatrice/rules/effects/effect_static.h>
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

// Prismatic Strands: the colour is chosen by the spell, and the Effect it makes is what prevents the damage.
const char *kStrands = "Name:Test Strands\nManaCost:1 W\nTypes:Instant\n"
                       "A:SP$ ChooseColor | Defined$ You | SubAbility$ DBEffect\n"
                       "SVar:DBEffect:DB$ Effect | ReplacementEffects$ RPrevent\n"
                       "SVar:RPrevent:Event$ DamageDone | Prevent$ True | ActiveZones$ Command | "
                       "ValidSource$ Card.ChosenColor | Description$ Prevent all damage a source of the chosen "
                       "colour would deal this turn.\n";

// Comply: the spell chooses a card name, and the Effect it makes bans casting spells with that name.
const char *kComply = "Name:Test Comply\nManaCost:U\nTypes:Instant\n"
                      "A:SP$ NameCard | Defined$ You | ChooseFromList$ Test Bolt,Test Green Bolt | SubAbility$ DBEffect\n"
                      "SVar:DBEffect:DB$ Effect | StaticAbilities$ STBan\n"
                      "SVar:STBan:Mode$ CantBeCast | ValidCard$ Card.NamedCard | Caster$ Opponent | "
                      "Description$ No player may cast a spell with the chosen name.\n";

const char *kScripts[][2] = {
    {"strands", kStrands},
    {"comply", kComply},
    {"bolt", "Name:Test Bolt\nManaCost:R\nColors:red\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"greenbolt", "Name:Test Green Bolt\nManaCost:G\nColors:green\nTypes:Instant\n"
                  "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Strands", "Test Bolt", "Test Green Bolt", "Test Comply"}) {
        for (int i = 0; i < 20; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class RememberedEffectTest : public ::testing::Test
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

    /// Moves the first card called @p name from the hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static int count(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode arrow(Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return spell->getZone()->getPlayer()->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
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

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    /// Answers the open prompt with the option keyed @p key.
    void answer(const QString &key, GameEventStorage &ges)
    {
        ASSERT_NE(pendingId(), 0u) << key.toStdString();
        const int option = pendingOptionIndex(game, key);
        ASSERT_GE(option, 0) << key.toStdString();
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(static_cast<unsigned>(option));
        ResponseContainer rc(0);
        ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    /// Every game-log notice of @p ges, type and reason, for a failure message.
    static QString noticesOf(const GameEventStorage &ges)
    {
        QStringList out;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                out << QString::number(static_cast<int>(notice.notice_type())) + QLatin1Char(':') +
                           QString::fromStdString(notice.reason());
            }
        }
        return out.join(QStringLiteral(" | "));
    }

    /// Resolves @p spell and answers its prompts with @p keys, in order.
    void resolveChoosing(Server_Card *spell, const QStringList &keys)
    {
        GameEventStorage asked;
        ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk) << noticesOf(asked).toStdString();
        for (const QString &key : keys) {
            GameEventStorage ges;
            answer(key, ges);
        }
        ASSERT_EQ(pendingId(), 0u);
    }

    /// Puts a bolt of @p name on the stack aimed at @p victim and resolves it.
    void fireBolt(const char *name, Server_Player *victim)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(arrow(spell, victim), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    }
};

/// Reasons the support check gives a script: empty when the whole face is automated.
QStringList reasonsOf(const char *script)
{
    const rules::CardScript parsed = rules::CardScript::parse(QString::fromLatin1(script));
    if (parsed.faces.isEmpty()) {
        return {QStringLiteral("no face")};
    }
    QStringList reasons;
    for (const auto &ability : rules::checkSupport(parsed.faces.first()).abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

// The spell chooses a colour and the Effect it makes reads it: the reader check knows the Effect keeps it.
TEST(T8504Support, AnEffectThatReadsTheSpellsChosenColourIsSupported)
{
    const QStringList reasons = reasonsOf(kStrands);
    EXPECT_FALSE(reasons.contains(QStringLiteral("choose:spell-reader"))) << reasons.join(',').toStdString();
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// Same for the chosen name, read by the Effect's cast restriction (`ValidCard$ Card.NamedCard`).
TEST(T8504Support, AnEffectThatReadsTheSpellsChosenNameIsSupported)
{
    const QStringList reasons = reasonsOf(kComply);
    EXPECT_FALSE(reasons.contains(QStringLiteral("choose:spell-reader"))) << reasons.join(',').toStdString();
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// The Effect keeps the chosen colour after the spell left: only that colour's damage is prevented.
TEST_F(RememberedEffectTest, TheChosenColourShieldsOnlyThatColour)
{
    startGame();
    Server_Card *strands = put(players[0], "Test Strands", ZoneNames::STACK);
    ASSERT_NE(strands, nullptr);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(strands, {QStringLiteral("Red")}));
    ASSERT_EQ(count(players[0], ZoneNames::GRAVE, "Test Strands"), 1) << "the spell left before the shield is read";

    ASSERT_NO_FATAL_FAILURE(fireBolt("Test Bolt", players[1]));
    EXPECT_EQ(life(players[1]), 40) << "the red source's damage is prevented";

    ASSERT_NO_FATAL_FAILURE(fireBolt("Test Green Bolt", players[1]));
    EXPECT_EQ(life(players[1]), 37) << "another colour still deals its damage";
}

// The shield ends with the turn: the same red source deals damage afterwards.
TEST_F(RememberedEffectTest, TheShieldEndsWithTheTurn)
{
    startGame();
    Server_Card *strands = put(players[0], "Test Strands", ZoneNames::STACK);
    ASSERT_NE(strands, nullptr);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(strands, {QStringLiteral("Red")}));
    ASSERT_NO_FATAL_FAILURE(fireBolt("Test Bolt", players[1]));
    EXPECT_EQ(life(players[1]), 40);

    game->nextTurn();
    ASSERT_NO_FATAL_FAILURE(fireBolt("Test Bolt", players[1]));
    EXPECT_EQ(life(players[1]), 37) << "the Effect lapsed with the turn";
}

// Undoing the prevented damage brings the shield back: the Effect was not spent.
TEST_F(RememberedEffectTest, UndoOfThePreventedDamageBringsTheShieldBack)
{
    startGame();
    Server_Card *strands = put(players[0], "Test Strands", ZoneNames::STACK);
    ASSERT_NE(strands, nullptr);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(strands, {QStringLiteral("Red")}));
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_NE(bolt, nullptr);
    ASSERT_EQ(arrow(bolt, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    ASSERT_NO_FATAL_FAILURE(fireBolt("Test Bolt", players[1]));
    EXPECT_EQ(life(players[1]), 40) << "the shield is still there";
}

// The Effect keeps the chosen name: the named spell can't be cast while it runs, another one can, and the ban ends
// with the turn.
TEST_F(RememberedEffectTest, TheChosenNameBansCastingOnlyThatName)
{
    startGame();
    Server_Card *named = put(players[1], "Test Bolt", ZoneNames::HAND);
    Server_Card *other = put(players[1], "Test Green Bolt", ZoneNames::HAND);
    ASSERT_TRUE(named && other);
    Server_Card *comply = put(players[0], "Test Comply", ZoneNames::STACK);
    ASSERT_NE(comply, nullptr);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(comply, {QStringLiteral("Test Bolt")}));
    ASSERT_EQ(count(players[0], ZoneNames::GRAVE, "Test Comply"), 1) << "the spell left before the ban is read";

    EXPECT_FALSE(serverrules::castRestriction(game, server.library, players[1]->getPlayerId(), named,
                                              ZoneNames::HAND)
                     .isEmpty())
        << "the named spell is banned";
    EXPECT_TRUE(serverrules::castRestriction(game, server.library, players[1]->getPlayerId(), other,
                                            ZoneNames::HAND)
                    .isEmpty())
        << "another name is not";

    game->nextTurn();
    EXPECT_TRUE(serverrules::castRestriction(game, server.library, players[1]->getPlayerId(), named,
                                            ZoneNames::HAND)
                    .isEmpty())
        << "the Effect lapsed with the turn";
}

} // namespace
