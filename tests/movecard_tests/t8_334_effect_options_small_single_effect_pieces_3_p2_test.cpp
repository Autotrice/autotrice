/** @file t8_334_effect_options_small_single_effect_pieces_3_p2_test.cpp
 *  @brief t8-334: Effect options small single-effect pieces 3 part 2. A delayed trigger's `Stackable$ False` keeps
 *         one identical entry (the phase trigger fires once, not once per resolve); `True` makes every copy.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/keyword_grant.h>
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
    // The same delayed upkeep trigger twice: Stackable$ False keeps one, True keeps both.
    {"echo", "Name:Test Echo\nManaCost:1 W\nTypes:Sorcery\n"
             "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ Delay\n"
             "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ Heal | "
             "Stackable$ False\n"
             "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"chorus", "Name:Test Chorus\nManaCost:1 W\nTypes:Sorcery\n"
               "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ Delay\n"
               "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ Heal | "
               "Stackable$ True\n"
               "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Hammerheim's shape: loses every keyword of the `walk` family, whatever the target has now.
    {"walker", "Name:Test Walker\nManaCost:1 G\nTypes:Creature Beast\nPT:2/2\nK:Forestwalk\nK:Islandwalk\n"},
    {"lose walk", "Name:Lose Walk\nManaCost:B\nTypes:Instant\n"
                  "A:SP$ Debuff | ValidTgts$ Creature | AllSuffixKeywords$ walk | "
                  "SpellDescription$ Target creature loses all landwalk abilities until end of turn.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Echo", "Test Echo", "Test Chorus", "Test Chorus", "Test Walker", "Lose Walk", "Lose Walk"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TrainT8334EffectOptionsSmallSingleEffectPieces3P2Test : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::STACK)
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

    static Response::ResponseCode arrow(Server_Player *player, Server_Card *spell, Server_Card *target)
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Resolves one copy of @p name from the active player's hand/library.
    void cast(const QString &name)
    {
        Server_Card *spell = put(players[0], name);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    }
};

TEST(TrainT8334EffectOptionsSupport, StackableIsReadOnADelayedTrigger)
{
    const QMap<QString, QString> svars = {
        {"Heal", "DB$ GainLife | Defined$ You | LifeAmount$ 2"},
        {"Off", "DB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | Execute$ Heal | Stackable$ False"},
        {"On", "DB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | Execute$ Heal | Stackable$ True"},
        {"Odd", "DB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | Execute$ Heal | Stackable$ Bogus"},
    };
    const auto parse = [&](const char *name) {
        return rules::DelayedTriggerSpec::parse(rules::ScriptAbility::parse(svars.value(name)), svars);
    };
    const rules::DelayedTriggerSpec off = parse("Off");
    EXPECT_TRUE(off.supported()) << off.reasons.join(",").toStdString();
    EXPECT_FALSE(off.stackable);
    const rules::DelayedTriggerSpec on = parse("On");
    EXPECT_TRUE(on.supported()) << on.reasons.join(",").toStdString();
    EXPECT_TRUE(on.stackable);
    EXPECT_TRUE(parse("Odd").reasons.contains("param:DelayedTrigger.Stackable.Bogus"));
}

TEST(TrainT8334EffectOptionsSupport, DealDamageReadsXAnnounceTitle)
{
    const QStringList reasons = rules::checkAbilityLink(rules::ScriptAbility::parse(
        "SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1 | XAnnounceTitle$ mana value of Equipment to unattach"));
    EXPECT_FALSE(reasons.contains("param:DealDamage.XAnnounceTitle")) << reasons.join(",").toStdString();
}

TEST(TrainT8334EffectOptionsSupport, DebuffReadsAllSuffixKeywords)
{
    const QStringList reasons = rules::checkAbilityLink(
        rules::ScriptAbility::parse("SP$ Debuff | ValidTgts$ Creature | AllSuffixKeywords$ walk"));
    EXPECT_FALSE(reasons.contains("param:Debuff.AllSuffixKeywords")) << reasons.join(",").toStdString();
    EXPECT_FALSE(reasons.contains("param:Debuff.Keywords")) << reasons.join(",").toStdString();
    // The family is matched against the live keyword, including the dynamic landwalk forms.
    EXPECT_TRUE(rules::keywordRemovalMatches("AllSuffixKeywords:walk", "Forestwalk"));
    EXPECT_TRUE(rules::keywordRemovalMatches("AllSuffixKeywords:walk", "Landwalk:Forest"));
    EXPECT_FALSE(rules::keywordRemovalMatches("AllSuffixKeywords:walk", "Flying"));
}

TEST_F(TrainT8334EffectOptionsSmallSingleEffectPieces3P2Test, AllSuffixKeywordsLosesEveryWalkUntilEndOfTurn)
{
    startGame();
    Server_Card *walker = put(players[0], "Test Walker", ZoneNames::TABLE);
    ASSERT_NE(walker, nullptr);
    ASSERT_TRUE(combatKeywordsOf(server.library, walker).contains("Forestwalk"));
    ASSERT_TRUE(combatKeywordsOf(server.library, walker).contains("Islandwalk"));
    Server_Card *spell = put(players[0], "Lose Walk");
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, walker), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_FALSE(combatKeywordsOf(server.library, walker).contains("Forestwalk"));
    EXPECT_FALSE(combatKeywordsOf(server.library, walker).contains("Islandwalk"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(combatKeywordsOf(server.library, walker).contains("Forestwalk"));
}

TEST_F(TrainT8334EffectOptionsSmallSingleEffectPieces3P2Test, NonStackableDelayedTriggerIsMadeOnce)
{
    startGame();
    cast("Test Echo");
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    cast("Test Echo"); // the same script from a card of the same name: no second entry
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk); // takes back the second resolve: the first entry stays
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 0);
}

TEST_F(TrainT8334EffectOptionsSmallSingleEffectPieces3P2Test, StackableTrueMakesEveryCopy)
{
    startGame();
    cast("Test Chorus");
    cast("Test Chorus");
    EXPECT_EQ(game->getEffectStatics().size(), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

} // namespace
