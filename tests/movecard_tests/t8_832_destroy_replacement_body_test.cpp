// t8-832: an Aura whose own `Event$ Destroy | ValidCard$ Card.EnchantedBy` replacement sacrifices it instead
// (Crackling Emergence, Harmonious Emergence). The enchanted permanent is not destroyed, keeps its damage and gains
// indestructible until end of turn. Destroy effects, DestroyAll and lethal damage all follow it; undo restores it.
// Made-up cards.

#include "game/effect_handler.h"
#include "game/effects/resolve_arms.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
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
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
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
    {"emerge", "Name:Test Emergence\nManaCost:1 R\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
               "R:Event$ Destroy | ValidCard$ Card.EnchantedBy | ReplaceWith$ Egress | Description$ x\n"
               "SVar:Egress:DB$ Sacrifice | SubAbility$ DBPump\nSVar:DBPump:DB$ Pump | Defined$ Enchanted | KW$ "
               "Indestructible\n"},
    {"emerge2", "Name:Test Emergence Two\nManaCost:1 R\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                "R:Event$ Destroy | ValidCard$ Card.EnchantedBy | ReplaceWith$ Egress | Description$ x\n"
                "SVar:Egress:DB$ Sacrifice | SubAbility$ DBPump\nSVar:DBPump:DB$ Pump | Defined$ Enchanted | KW$ "
                "Indestructible\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/3\n"},
    {"judgment", "Name:Test Judgment\nManaCost:4\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature\n"},
    {"purge", "Name:Test Purge\nManaCost:4\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature,Enchantment\n"},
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

class EmergenceTest : public ::testing::Test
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

TEST_F(EmergenceTest, ADestroyEffectSacrificesTheAuraAndTheHostGainsIndestructible)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[1], "Test Emergence", bear), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Doom", bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Emergence"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains(QStringLiteral("Indestructible")));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Emergence"), 1);
    EXPECT_EQ(bear->getAttachedCards().size(), 1);
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains(QStringLiteral("Indestructible")));
}

TEST_F(EmergenceTest, LethalDamageSacrificesTheAuraAndTheDamageStaysMarked)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[1], "Test Emergence", bear), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Bolt", bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Emergence"), 1);
    EXPECT_EQ(bear->getDamage(), 3) << "this is not umbra armor: the damage is not removed";
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains(QStringLiteral("Indestructible")));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Emergence"), 1);
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains(QStringLiteral("Indestructible")));
}

TEST_F(EmergenceTest, ADestroyAllSacrificesTheAuraInsteadOfDestroyingTheHost)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[1], "Test Emergence", bear), nullptr);
    Server_Card *other = put(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(other, nullptr);
    Server_Card *spell = put(players[0], "Test Judgment", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Emergence"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 0) << "an unenchanted creature is still destroyed";
}

TEST_F(EmergenceTest, ASweepThatAlsoDestroysTheSacrificedAuraIsRefusedAndChangesNothing)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[1], "Test Emergence", bear), nullptr);
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Emergence"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Emergence"), 0);
}

TEST_F(EmergenceTest, TwoReplacementsAreTheControllersChoiceSoTheResolveIsRefused)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[1], "Test Emergence", bear), nullptr);
    ASSERT_NE(attach(players[1], "Test Emergence Two", bear), nullptr);
    GameEventStorage ges;
    EXPECT_NE(castAt(players[0], "Test Doom", bear, ges), Response::RespOk);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Emergence"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Emergence Two"), 1);
}

} // namespace

TEST(EmergenceParse, OnlyTheExactShapeIsRead)
{
    using namespace rules;
    const auto kindOf = [](const QString &aura, const QString &egress, const QString &pump) {
        const QString text = QStringLiteral("Name:T\nTypes:") + aura +
                             QStringLiteral("\nK:Enchant:Land\nR:Event$ Destroy | ValidCard$ Card.EnchantedBy | "
                                            "ReplaceWith$ E | Description$ d\nSVar:E:") +
                             egress + QStringLiteral("\nSVar:P:") + pump + QLatin1Char('\n');
        const CardFace face = CardScript::parse(text).faces[0];
        return ReplacementSpec::parse(face, face.replacements[0]).kind;
    };
    const QString egress = QStringLiteral("DB$ Sacrifice | SubAbility$ P");
    const QString pump = QStringLiteral("DB$ Pump | Defined$ Enchanted | KW$ Indestructible");
    EXPECT_EQ(kindOf("Enchantment Aura", egress, pump), ReplacementSpec::EnchantedDestroySacrificeLine);
    EXPECT_EQ(kindOf("Enchantment", egress, pump), ReplacementSpec::Unsupported);
    EXPECT_EQ(kindOf("Enchantment Aura", "DB$ Sacrifice | Defined$ Enchanted | SubAbility$ P", pump),
              ReplacementSpec::Unsupported);
    EXPECT_EQ(kindOf("Enchantment Aura", egress, "DB$ Pump | Defined$ Enchanted | KW$ Flying"),
              ReplacementSpec::Unsupported);
    EXPECT_EQ(kindOf("Enchantment Aura", egress, "DB$ Pump | Defined$ Self | KW$ Indestructible"),
              ReplacementSpec::Unsupported);
}
