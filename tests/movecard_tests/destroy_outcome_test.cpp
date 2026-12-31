// destroyOutcome: one answer to "what happens if this permanent is destroyed" for the Destroy arm, the Destroy$ True
// sacrifice (Imperial Edict), a replacement body's Destroy and the end-step Destroy duty. Made-up cards.

#include "game/effect_handler.h"
#include "game/effects/resolve_arms.h"
#include "game/effects/resolve_internal.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_eval_cache.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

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
    {"umbra", "Name:Test Umbra\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\nK:Umbra armor\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/3\n"},
    {"hardbear", "Name:Test Hard Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/3\nK:Indestructible\n"},
    {"surge", "Name:Test Doomed Surge\nManaCost:1 R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | "
              "AtEOT$ Destroy\n"},
    {"shield", "Name:Test Shield\nManaCost:G\nTypes:Instant\nA:SP$ Regenerate | ValidTgts$ Creature\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"fog",
     "Name:Test Fog\nManaCost:2 R\nTypes:Enchantment\nS:Mode$ CantRegenerate | ValidCard$ Creature | Description$ x\n"},
    {"wipe", "Name:Test Wipe\nManaCost:2 U\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Permanent | "
             "RemoveAllAbilities$ True | Description$ x\n"},
    {"dress", "Name:Test Dress\nManaCost:1 U\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Creature | "
              "RemoveAllAbilities$ True | Description$ x\n"},
    {"hush", "Name:Test Hush\nManaCost:1 U\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Enchantment | "
             "RemoveAllAbilities$ True | Description$ x\n"},
    {"wings", "Name:Test Wings\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Creature | "
              "AddKeyword$ Flying | Description$ x\n"},
    {"ward", "Name:Test Bulwark\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Creature | "
             "AddKeyword$ Indestructible | Description$ x\n"},
    {"brittle", "Name:Test Brittle\nManaCost:1 B\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Creature | "
                "RemoveKeyword$ Indestructible | Description$ x\n"},
    {"seraph", "Name:Test Seraph\nManaCost:4 W W W\nTypes:Creature Angel\nPT:7/7\nK:Flying\n"
               "S:Mode$ Continuous | Affected$ Creature.withFlying+Other+YouCtrl | AddKeyword$ Indestructible | "
               "Description$ x\n"},
    {"claws", "Name:Test Claws\nManaCost:G\nTypes:Instant\nA:SP$ Debuff | ValidTgts$ Creature | Keywords$ Flying\n"},
    {"sphere", "Name:Test Sphere\nManaCost:2 R\nTypes:World Enchantment\nS:Mode$ Continuous | Affected$ Creature | "
               "RemoveKeyword$ Flying | Description$ x\n"},
    {"wrath", "Name:Test Wrath\nManaCost:2 W W\nTypes:Sorcery\n"
              "A:SP$ DestroyAll | ValidCards$ Creature | NoRegen$ True\n"},
    {"edict", "Name:Test Edict\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ Sacrifice | ValidTgts$ Opponent | SacValid$ Creature | Destroy$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const auto &script : kScripts) {
            // The deck names the card, not the script key: "Name:..." is its first line.
            const QString text = QString::fromUtf8(script[1]);
            const QString name = text.mid(5, text.indexOf(QLatin1Char('\n')) - 5);
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class DestroyOutcomeTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                Server_Card *card = cards[i];
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return card; // not the last of the zone: an undone spell can be back on the stack
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts @p auraName from @p player's library onto the battlefield and attaches it to @p host.
    Server_Card *attach(Server_Player *player, const QString &auraName, Server_Card *host)
    {
        Server_Card *aura = put(player, auraName, ZoneNames::TABLE);
        EXPECT_NE(aura, nullptr);
        if (aura && host) {
            aura->setParentCard(host);
        }
        return aura;
    }

    static void giveCounter(Server_Card *card, const char *type)
    {
        ASSERT_TRUE(card->setCounterByType(QString::fromLatin1(type), 1));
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

    /// Puts @p name on @p caster's stack, points it at @p target and resolves it.
    Response::ResponseCode
    castAt(Server_Player *caster, const QString &name, Server_ArrowTarget *target, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        if (!spell) {
            return Response::RespInvalidData;
        }
        EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        return resolve(caster, spell, ges);
    }
};

TEST_F(DestroyOutcomeTest, SacrificeDestroyRefusesAPermanentSavedByUmbraArmor)
{
    // CR 702.89a: Umbra armor replaces the destruction. The Destroy$ True sacrifice used to move the creature anyway.
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[1], "Test Umbra", bear), nullptr);
    GameEventStorage ges;
    castAt(players[0], "Test Edict", players[1], ges);
    EXPECT_TRUE(refusalOf(ges).contains(QStringLiteral("saved from destruction"))) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
}

TEST_F(DestroyOutcomeTest, SacrificeDestroyLeavesAnIndestructiblePermanentAlone)
{
    // CR 702.12b: the destroy does nothing to it, and the link still resolves.
    startGame();
    Server_Card *bear = put(players[1], "Test Hard Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(castAt(players[0], "Test Edict", players[1], ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Hard Bear"), 1);
}

TEST_F(DestroyOutcomeTest, SacrificeDestroyDestroysAPlainCreature)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Bear", ZoneNames::TABLE), nullptr);
    GameEventStorage ges;
    EXPECT_EQ(castAt(players[0], "Test Edict", players[1], ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(DestroyOutcomeTest, EndStepDestroyDutyLeavesAPermanentWithUmbraArmorAlone)
{
    // CR 702.89a: the duty moves the permanent directly, so it must not destroy what Umbra armor would save.
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[0], "Test Umbra", bear), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Doomed Surge", bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    game->setActivePhase(10);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
}

TEST_F(DestroyOutcomeTest, SacrificeDestroyIgnoresARegenerationShieldWhenCreaturesCantBeRegenerated)
{
    // CR 701.19c: a CantRegenerate static stops the shield, so the Destroy$ True sacrifice destroys the creature.
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    put(players[1], "Test Fog", ZoneNames::TABLE);
    GameEventStorage shieldEvents;
    ASSERT_EQ(castAt(players[1], "Test Shield", bear, shieldEvents), Response::RespOk);
    ASSERT_EQ(game->regenShieldsOf(players[1]->getPlayerId(), bear->getId()), 1);
    GameEventStorage ges;
    EXPECT_EQ(castAt(players[0], "Test Edict", players[1], ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(DestroyOutcomeTest, DestroyRefusesWhenItCantBeToldWhetherThePermanentIsIndestructible)
{
    // Two enchantments that each remove all abilities from every permanent, the other included: which abilities
    // remain can't be worked out. The printed Indestructible may be gone or not, so the destroy is left to the players.
    startGame();
    Server_Card *bear = put(players[1], "Test Hard Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    put(players[1], "Test Wipe", ZoneNames::TABLE);
    put(players[1], "Test Wipe", ZoneNames::TABLE);
    GameEventStorage ges;
    castAt(players[0], "Test Doom", bear, ges);
    EXPECT_TRUE(refusalOf(ges).contains(QStringLiteral("indestructible"))) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Hard Bear"), 1);
}

TEST_F(DestroyOutcomeTest, DestroyGoesOnWhenNothingCouldMakeThePermanentIndestructible)
{
    // The same board, but the creature has no Indestructible to lose: whichever enchantment wins, it is destroyed.
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    put(players[1], "Test Wipe", ZoneNames::TABLE);
    put(players[1], "Test Wipe", ZoneNames::TABLE);
    GameEventStorage ges;
    EXPECT_EQ(castAt(players[0], "Test Doom", bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(DestroyOutcomeTest, ASweepIsNotStoppedByAFlyingCounterUnderAnAbilityLoss)
{
    // Dress Down or Humility with a flying counter on a creature: whether it still flies can't be told (a counter has
    // no timestamp here), but it can't be indestructible, so Wrath of God destroys every creature.
    startGame();
    Server_Card *flyer = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(flyer, nullptr);
    ASSERT_NE(put(players[2], "Test Bear", ZoneNames::TABLE), nullptr);
    giveCounter(flyer, "flying");
    put(players[1], "Test Dress", ZoneNames::TABLE);
    bool unknown = false;
    combatKeywordsOf(server.library, flyer, &unknown);
    ASSERT_TRUE(unknown); // else this doesn't test what it says
    GameEventStorage ges;
    Server_Card *wrath = put(players[0], "Test Wrath", ZoneNames::STACK);
    EXPECT_EQ(resolve(players[0], wrath, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(DestroyOutcomeTest, ASweepIsLeftToThePlayersForAnIndestructibleCounterUnderAnAbilityLoss)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    giveCounter(bear, "indestructible");
    put(players[1], "Test Dress", ZoneNames::TABLE);
    GameEventStorage ges;
    resolve(players[0], put(players[0], "Test Wrath", ZoneNames::STACK), ges);
    EXPECT_TRUE(refusalOf(ges).contains(QStringLiteral("indestructible"))) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(DestroyOutcomeTest, IndestructibleThatHangsOnADoubtfulFlyingIsInDoubtToo)
{
    // Sephara, Sky's Blade gives flyers indestructible. Canopy Claws takes flying from one, and later it gets a flying
    // counter: whether it flies can't be told, so neither can whether it is indestructible.
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(other, nullptr);
    Server_Card *seraph = put(players[1], "Test Seraph", ZoneNames::TABLE);
    for (Server_Card *target : {bear, other}) {
        GameEventStorage clawed;
        ASSERT_EQ(castAt(players[0], "Test Claws", target, clawed), Response::RespOk)
            << refusalOf(clawed).toStdString();
        giveCounter(target, "flying");
    }
    using resolveinternal::DestroyKeywords;
    using resolveinternal::destroyKeywordsOf;
    EXPECT_EQ(destroyKeywordsOf(server.library, other), DestroyKeywords::Destructible) << "not the Seraph's side";
    EXPECT_EQ(destroyKeywordsOf(server.library, seraph), DestroyKeywords::Destructible) << "only other creatures";
    {
        const serverrules::BoardEvalScope scope(game, server.library);
        EXPECT_EQ(destroyKeywordsOf(server.library, bear), DestroyKeywords::Unknown);
        EXPECT_EQ(destroyKeywordsOf(server.library, other), DestroyKeywords::Destructible);
    }
    GameEventStorage ges;
    castAt(players[0], "Test Doom", bear, ges);
    EXPECT_TRUE(refusalOf(ges).contains(QStringLiteral("indestructible"))) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    GameEventStorage plain;
    EXPECT_EQ(castAt(players[0], "Test Doom", other, plain), Response::RespOk) << refusalOf(plain).toStdString();
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(DestroyOutcomeTest, IndestructibleIsInDoubtWhenAStaticMayTakeTheFlyingItHangsOn)
{
    // Gravity Sphere ("all creatures lose flying") instead of Canopy Claws.
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    put(players[1], "Test Seraph", ZoneNames::TABLE);
    giveCounter(bear, "flying");
    EXPECT_EQ(resolveinternal::destroyKeywordsOf(server.library, bear),
              resolveinternal::DestroyKeywords::Indestructible);
    put(players[1], "Test Sphere", ZoneNames::TABLE);
    EXPECT_EQ(resolveinternal::destroyKeywordsOf(server.library, bear), resolveinternal::DestroyKeywords::Unknown);
}

TEST_F(DestroyOutcomeTest, OnlyADoubtAboutIndestructibleCounts)
{
    // Two enchantments that remove all abilities from enchantments, each other included: whether a third one still
    // works can't be told. What that third one gives or takes decides whether a destroy can go on.
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *hard = put(players[1], "Test Hard Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(hard, nullptr);
    put(players[1], "Test Hush", ZoneNames::TABLE);
    put(players[1], "Test Hush", ZoneNames::TABLE);
    using resolveinternal::DestroyKeywords;
    using resolveinternal::destroyKeywordsOf;
    EXPECT_EQ(destroyKeywordsOf(server.library, bear), DestroyKeywords::Destructible);
    EXPECT_EQ(destroyKeywordsOf(server.library, hard), DestroyKeywords::Indestructible);

    put(players[1], "Test Wings", ZoneNames::TABLE); // may give flying
    bool unknown = false;
    QStringList uncertain;
    combatKeywordsOf(server.library, bear, &unknown, &uncertain);
    EXPECT_TRUE(unknown);
    EXPECT_EQ(uncertain, QStringList{QStringLiteral("Flying")});
    EXPECT_EQ(destroyKeywordsOf(server.library, bear), DestroyKeywords::Destructible);
    EXPECT_EQ(destroyKeywordsOf(server.library, hard), DestroyKeywords::Indestructible);

    put(players[1], "Test Brittle", ZoneNames::TABLE); // may take Indestructible
    EXPECT_EQ(destroyKeywordsOf(server.library, bear), DestroyKeywords::Destructible);
    EXPECT_EQ(destroyKeywordsOf(server.library, hard), DestroyKeywords::Unknown);

    put(players[1], "Test Bulwark", ZoneNames::TABLE); // may give Indestructible
    EXPECT_EQ(destroyKeywordsOf(server.library, bear), DestroyKeywords::Unknown);
    {
        // The cached answer names the same keywords.
        const serverrules::BoardEvalScope scope(game, server.library);
        EXPECT_EQ(destroyKeywordsOf(server.library, bear), DestroyKeywords::Unknown);
        EXPECT_EQ(destroyKeywordsOf(server.library, bear), DestroyKeywords::Unknown);
    }
}

} // namespace
