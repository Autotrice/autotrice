/** @file t8_147_key_triggerzones_trigger_zone_across_5_effects_test.cpp
 *  @brief T8-147: `TriggerZones$` on the zones a watcher can sit in. A card in hand, in its library or on the stack
 *         is a watcher for the triggers that name that zone, and the spell's own watcher answers `TriggerZones$
 *         Stack`. Made-up scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_trigger_offers.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

// One static trigger per watcher zone: each fires on a spell cast and gains 1 life, so an offer is easy to see.
const char *kHandWatch = "Name:Test Hand Watch\nManaCost:1\nTypes:Creature Spirit\nPT:1/1\n"
                         "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | TriggerZones$ Hand | "
                         "Execute$ TrigLife\n"
                         "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n";
const char *kLibraryWatch = "Name:Test Library Watch\nManaCost:1\nTypes:Creature Spirit\nPT:1/1\n"
                            "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | "
                            "TriggerZones$ Library | Execute$ TrigLife\n"
                            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n";
const char *kStackSelf = "Name:Test Stack Self\nManaCost:1\nTypes:Creature Spirit\nPT:1/1\n"
                         "T:Mode$ SpellCast | ValidCard$ Card.Self | TriggerZones$ Stack | Execute$ TrigLife\n"
                         "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n";
const char *kGraveWatch = "Name:Test Grave Watch\nManaCost:1\nTypes:Creature Spirit\nPT:1/1\n"
                          "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | "
                          "TriggerZones$ Graveyard | Execute$ TrigLife\n"
                          "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n";
const char *kSpell = "Name:Test Spell\nManaCost:1 R\nTypes:Sorcery\n";

class TriggerZonesTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};
    /// The named cards the deck holds beside its lands, so a test finds each one in the library and moves it.
    QStringList extras;

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("handwatch", kHandWatch);
        server.library.addScript("librarywatch", kLibraryWatch);
        server.library.addScript("stackself", kStackSelf);
        server.library.addScript("gravewatch", kGraveWatch);
        server.library.addScript("spell", kSpell);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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

    std::string makeDeck() const
    {
        DeckList deck;
        for (const QString &name : extras) {
            deck.addCard(name, "main");
        }
        for (int i = 0; i < 20; ++i) {
            deck.addCard("Forest", "main");
        }
        return deck.writeToString_Native().toStdString();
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
        return player->getZones().value(name);
    }

    /// Moves the first card called @p name from @p from to @p to and returns it.
    static Server_Card *move(Server_Player *player, const QString &name, const char *from, const char *to)
    {
        Server_CardZone *source = zone(player, from);
        Server_CardZone *dest = zone(player, to);
        const QList<Server_Card *> cards = source->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = dest->getCards();
            CardToMove cardToMove;
            cardToMove.set_card_id(QLatin1String(from) == ZoneNames::DECK ? i : cards[i]->getId());
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, source, {&cardToMove}, dest, 0, 0), Response::RespOk);
            for (Server_Card *moved : dest->getCards()) {
                if (!before.contains(moved)) {
                    return moved;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in " << from;
        return nullptr;
    }

    /// The cast event the server notes for a spell on the stack, offered as one command.
    static int
    castAndOffer(Server_Game *game, const rules::CardScriptLibrary &library, Server_Player *caster, Server_Card *spell)
    {
        TriggerEvent event;
        event.kind = rules::TriggerSpec::Event::SpellCast;
        event.subject = spell;
        event.name = spell->getName();
        event.activeFace = spell->getActiveFace();
        event.providerId = spell->getProviderId();
        event.controllerId = caster->getPlayerId();
        event.turnPlayerId = game->getActivePlayer();
        event.spell = serverrules::spellFactsOf(library, spell, true);
        event.facts = event.spell.card;
        GameEventStorage ges;
        QList<QPair<int, int>> created;
        offerTriggers(game, {event}, ges, &created);
        return int(created.size());
    }
};

TEST_F(TriggerZonesTest, HandWatcherSeesASpellCast)
{
    extras = {QStringLiteral("Test Hand Watch"), QStringLiteral("Test Spell")};
    startGame();
    ASSERT_NE(move(players[0], QStringLiteral("Test Hand Watch"), ZoneNames::DECK, ZoneNames::HAND), nullptr);
    Server_Card *spell = move(players[0], QStringLiteral("Test Spell"), ZoneNames::DECK, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(castAndOffer(game, server.library, players[0], spell), 1)
        << "a static trigger on a card in hand watches the spells cast while it waits there";
}

TEST_F(TriggerZonesTest, LibraryWatcherSeesASpellCast)
{
    extras = {QStringLiteral("Test Library Watch"), QStringLiteral("Test Spell")};
    startGame();
    // The watcher stays in the library: no move needed, the deck put it there.
    Server_Card *spell = move(players[0], QStringLiteral("Test Spell"), ZoneNames::DECK, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(castAndOffer(game, server.library, players[0], spell), 1)
        << "a card in its library is a watcher for the triggers that name Library";
}

TEST_F(TriggerZonesTest, SpellOnTheStackAnswersTriggerZonesStack)
{
    extras = {QStringLiteral("Test Stack Self")};
    startGame();
    Server_Card *spell = move(players[0], QStringLiteral("Test Stack Self"), ZoneNames::DECK, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(castAndOffer(game, server.library, players[0], spell), 1)
        << "the spell's own watcher is on the stack, so TriggerZones$ Stack does not hide it";
}

TEST_F(TriggerZonesTest, AWatcherOnlySeesFromItsOwnZone)
{
    extras = {QStringLiteral("Test Grave Watch"), QStringLiteral("Test Spell")};
    startGame();
    ASSERT_NE(move(players[0], QStringLiteral("Test Grave Watch"), ZoneNames::DECK, ZoneNames::HAND), nullptr);
    Server_Card *spell = move(players[0], QStringLiteral("Test Spell"), ZoneNames::DECK, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(castAndOffer(game, server.library, players[0], spell), 0)
        << "a TriggerZones$ Graveyard card in hand is not a watcher";
    ASSERT_NE(move(players[0], QStringLiteral("Test Grave Watch"), ZoneNames::HAND, ZoneNames::GRAVE), nullptr);
    EXPECT_EQ(castAndOffer(game, server.library, players[0], spell), 1) << "the same card in the graveyard is";
}

TEST(AnteLeaveZone, RawAnteIsSkippedWhenAnotherZoneRemains)
{
    // Imperial Cosmographer / Taeko / Three Tree Scribe: no card is ever in or moves to the ante zone.
    for (const char *valid : {"Creature.Other+YouCtrl", "Card.Self,Creature.Other+YouCtrl"}) {
        const rules::TriggerSpec spec = rules::TriggerSpec::parse(rules::ScriptAbility::parse(
            QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Ante,Command,Exile,Hand,Library | "
                           "ValidCard$ %1 | Execute$ X")
                .arg(QLatin1String(valid))));
        EXPECT_TRUE(spec.supported()) << spec.unsupported.join(",").toStdString();
        EXPECT_EQ(spec.destinationZones, (QStringList{"command", "rfg", "hand", "deck"}));
    }
}

TEST(AnteLeaveZone, AnteOnlyListStaysUnsupported)
{
    const rules::TriggerSpec spec = rules::TriggerSpec::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Ante | ValidCard$ Creature | "
                       "Execute$ X")));
    EXPECT_FALSE(spec.supported());
    EXPECT_EQ(spec.unsupported, QStringList{"trigger-zone:Destination.Ante"});
}

} // namespace
