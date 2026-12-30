/** @file choose_type_spell_test.cpp
 *  @brief Tests for CHOOSE-TYPE-SPELLS: `ChooseType` in an instant or sorcery. The type lasts for that one resolve and
 *         is read by its later links (a mass move, a mass pump, a count); a link the server can't give it to is refused
 *         before anything is asked. Made-up cards; the last tests read the real scripts (FORGE_CARDSFOLDER).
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
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

/// Real instants and sorceries of the shape, and whether every link of them is automated now.
const struct
{
    const char *file;
    const char *name;
    bool automated;
} kRealScripts[] = {
    {"r/raise_the_palisade.txt", "Raise the Palisade", true},
    {"b/bloodline_bidding.txt", "Bloodline Bidding", true},
    {"c/creeping_renaissance.txt", "Creeping Renaissance", true},
    {"c/crippling_fear.txt", "Crippling Fear", true},
    {"a/and_they_shall_know_no_fear.txt", "And They Shall Know No Fear", true},
    {"d/defensive_maneuvers.txt", "Defensive Maneuvers", true},
    {"o/outbreak.txt", "Outbreak", true},
    {"t/tribal_unity.txt", "Tribal Unity", true},
    {"w/witchs_vengeance.txt", "Witch's Vengeance", true},
    {"d/distant_melody.txt", "Distant Melody", true},
    {"h/harmonized_crescendo.txt", "Harmonized Crescendo", true},
    {"l/luminescent_rain.txt", "Luminescent Rain", true},
    {"c/coordinated_barrage.txt", "Coordinated Barrage", true},
    {"p/packs_disdain.txt", "Pack's Disdain", true},
    {"r/roar_of_the_crowd.txt", "Roar of the Crowd", true},
    {"p/pact_of_the_serpent.txt", "Pact of the Serpent", true},
    {"k/kindred_dominance.txt", "Kindred Dominance", true},
    {"k/kindred_judgment.txt", "Kindred Judgment", true},
    {"e/extinction.txt", "Extinction", true},
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"shifter", "Name:Test Shifter\nManaCost:2\nTypes:Creature Shapeshifter\nPT:1/1\nK:Changeling\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"goblin", "Name:Test Goblin\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"},
    // t8-925: Banner of Kinship's own text, and the same with the counter amount made up.
    {"banner", "Name:Test Banner\nManaCost:5\nTypes:Artifact\n"
               "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ChooseCT | "
               "ReplacementResult$ Updated | Description$ As this enters, choose a creature type.\n"
               "SVar:ChooseCT:DB$ ChooseType | Defined$ You | Type$ Creature | AILogic$ MostProminentInComputerDeck | "
               "SubAbility$ DBCounters\n"
               "SVar:DBCounters:DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ FELLOWSHIP | CounterNum$ X\n"
               "SVar:X:Count$Valid Creature.ChosenType+YouCtrl\n"},
    {"banneropp", "Name:Test Banner Opp\nManaCost:5\nTypes:Artifact\n"
                  "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ChooseCT | "
                  "ReplacementResult$ Updated | Description$ As this enters, choose a creature type.\n"
                  "SVar:ChooseCT:DB$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBCounters\n"
                  "SVar:DBCounters:DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ FELLOWSHIP | "
                  "CounterNum$ X\n"
                  "SVar:X:Count$Valid Creature.ChosenType+YouCtrl\n"
                  "SVar:DBMore:DB$ Draw | NumCards$ 1\n"},
    {"bannerbadtype", "Name:Test Banner Bad Type\nManaCost:5\nTypes:Artifact\n"
                      "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ChooseCT | "
                      "ReplacementResult$ Updated | Description$ As this enters, choose a type.\n"
                      "SVar:ChooseCT:DB$ ChooseType | Defined$ You | Type$ Enchantment\n"},
    {"banneropponent", "Name:Test Banner Opponent\nManaCost:5\nTypes:Artifact\n"
                       "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ChooseCT | "
                       "ReplacementResult$ Updated | Description$ As this enters, an opponent chooses a type.\n"
                       "SVar:ChooseCT:DB$ ChooseType | Defined$ Opponent | Type$ Creature\n"},
    {"bannerlife", "Name:Test Banner Draw\nManaCost:5\nTypes:Artifact\n"
                   "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ChooseCT | "
                   "ReplacementResult$ Updated | Description$ As this enters, choose a creature type.\n"
                   "SVar:ChooseCT:DB$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBDraw\n"
                   "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"palisade", "Name:Test Palisade\nManaCost:2\nTypes:Sorcery\n"
                 "A:SP$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBNext\n"
                 "SVar:DBNext:DB$ ChangeZoneAll | ChangeType$ Creature.IsNotChosenType | Origin$ Battlefield | "
                 "Destination$ Hand\n"},
    {"fear", "Name:Test Fear\nManaCost:2\nTypes:Sorcery\n"
             "A:SP$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBNext\n"
             "SVar:DBNext:DB$ PumpAll | ValidCards$ Creature.IsNotChosenType | NumAtt$ +3 | NumDef$ +3\n"},
    {"cheer", "Name:Test Cheer\nManaCost:2\nTypes:Instant\n"
              "A:SP$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBNext\n"
              "SVar:DBNext:DB$ PumpAll | ValidCards$ Creature.ChosenType | NumAtt$ +1 | NumDef$ +1\n"},
    {"melody", "Name:Test Melody\nManaCost:2\nTypes:Sorcery\n"
               "A:SP$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBNext\n"
               "SVar:DBNext:DB$ GainLife | LifeAmount$ X\n"
               "SVar:X:Count$Valid Permanent.ChosenType+YouCtrl/Times.2\n"},
    // t8-823: a random type from the targeted player's deck, then the life it counts.
    {"jaguar", "Name:Test Jaguar\nManaCost:2\nTypes:Sorcery\n"
               "A:SP$ ChooseType | ValidTgts$ Opponent | AtRandom$ True | Type$ CreatureInTargetedDeck | "
               "SubAbility$ DBNext\n"
               "SVar:DBNext:DB$ GainLife | LifeAmount$ X\n"
               "SVar:X:Count$Valid Permanent.ChosenType+YouCtrl/Times.2\n"},
    // No choice of its own: it must not read the one an earlier spell made.
    {"leech", "Name:Test Leech\nManaCost:2\nTypes:Sorcery\n"
              "A:SP$ ChangeZoneAll | ChangeType$ Creature.IsNotChosenType | Origin$ Battlefield | Destination$ Hand\n"},
    // J8: the mass destroy reads the type (kept apart from the refused ones below).
    {"purge", "Name:Test Purge\nManaCost:2\nTypes:Sorcery\n"
              "A:SP$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBNext\n"
              "SVar:DBNext:DB$ DestroyAll | ValidCards$ Creature.IsNotChosenType\n"},
    {"cull", "Name:Test Cull\nManaCost:2\nTypes:Sorcery\n"
             "A:SP$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBNext\n"
             "SVar:DBNext:DB$ DestroyAll | ValidCards$ Creature.ChosenType\n"},
    // Q3a: the dig-until, the discard pick and the animation read the type too.
    {"delve", "Name:Test Delve\nManaCost:2\nTypes:Sorcery\n"
              "A:SP$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBNext\n"
              "SVar:DBNext:DB$ DigUntil | Valid$ Creature.ChosenType | ValidDescription$ creature | "
              "FoundDestination$ Hand | RevealedDestination$ Graveyard\n"},
    {"purgehand", "Name:Test Purgehand\nManaCost:2\nTypes:Sorcery\n"
                  "A:SP$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBNext\n"
                  "SVar:DBNext:DB$ Discard | Defined$ Player.Opponent | Mode$ RevealDiscardAll | "
                  "DiscardValid$ Creature.ChosenType\n"},
    {"morph", "Name:Test Morph\nManaCost:2\nTypes:Instant\n"
              "A:SP$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBNext\n"
              "SVar:DBNext:DB$ Animate | ValidTgts$ Creature | Types$ ChosenType\n"},
    // The server can't hand the type to this link yet.
    {"wipe", "Name:Test Wipe\nManaCost:2\nTypes:Sorcery\n"
             "A:SP$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBNext\n"
             "SVar:DBNext:DB$ Play | Valid$ Card.ChosenType | Amount$ 1\n"},
    // The choice comes second, after a link that does something.
    {"late", "Name:Test Late\nManaCost:2\nTypes:Sorcery\n"
             "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBChoose\n"
             "SVar:DBChoose:DB$ ChooseType | Type$ Creature | SubAbility$ DBNext\n"
             "SVar:DBNext:DB$ Play | Valid$ Card.ChosenType | Amount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Palisade", "Test Fear", "Test Cheer", "Test Melody", "Test Leech", "Test Wipe", "Test Purge",
          "Test Cull", "Test Jaguar", "Test Late", "Test Delve", "Test Purgehand", "Test Morph", "Pact of the Serpent",
          "Raise the Palisade", "Roar of the Crowd", "Coordinated Barrage"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 8; ++i) {
        for (const char *name : {"Test Bear", "Test Elf", "Test Shifter", "Test Forest", "Test Goblin", "Test Banner",
                                 "Test Banner Draw"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ChooseTypeSpellTest : public ::testing::Test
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
        for (const auto &real : kRealScripts) {
            const QString text = realScript(real.file);
            if (!text.isEmpty()) {
                server.library.addScript(real.file, text);
            }
        }
        // The deck holds two real cards. Without FORGE_CARDSFOLDER they get a made-up script of the same name and
        // types, so the deck (and its shuffled order) is the same either way and no library card is one the server
        // has no script for (a dig-until would stop to ask about it). The tests that read the real text skip then.
        const char *kRealStandIns[][3] = {
            {"p/pact_of_the_serpent.txt", "pact_stand_in",
             "Name:Pact of the Serpent\nManaCost:1 B B\nTypes:Kindred Sorcery Serpent\n"},
            {"r/raise_the_palisade.txt", "palisade_stand_in", "Name:Raise the Palisade\nManaCost:4 G\nTypes:Sorcery\n"},
            {"c/coordinated_barrage.txt", "barrage_stand_in", "Name:Coordinated Barrage\nManaCost:W\nTypes:Instant\n"},
            {"r/roar_of_the_crowd.txt", "roar_stand_in", "Name:Roar of the Crowd\nManaCost:3 R\nTypes:Sorcery\n"},
        };
        for (const auto &standIn : kRealStandIns) {
            if (realScript(standIn[0]).isEmpty()) {
                server.library.addScript(standIn[1], standIn[2]);
            }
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

    /// Moves the first card called @p name from the library to @p zone and returns it. A zone that already holds
    /// cards (the stack) may put the newcomer anywhere in its list, so it is found as the card not there before.
    /// (A `.last()` here once handed back the spell already on the stack.)
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                const QList<Server_Card *> before = to->getCards();
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
                ADD_FAILURE() << "no new " << name.toStdString();
                return nullptr;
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

    static int handSize(Server_Player *player)
    {
        return player->getZones().value(ZoneNames::HAND)->getCards().size();
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    /// Answers the open prompt with the creature type @p type.
    Response::ResponseCode choose(const QString &type, GameEventStorage &ges)
    {
        const int option = pendingOptionIndex(game, type);
        EXPECT_GE(option, 0) << type.toStdString();
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(static_cast<unsigned>(option));
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    /// Resolves @p spell and answers its one prompt with @p type.
    void resolveChoosing(Server_Card *spell, const QString &type)
    {
        GameEventStorage asked;
        ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk) << refusalOf(asked).toStdString();
        ASSERT_NE(pendingId(), 0u) << "the type is asked for";
        GameEventStorage ges;
        ASSERT_EQ(choose(type, ges), Response::RespOk) << refusalOf(ges).toStdString();
        ASSERT_EQ(pendingId(), 0u);
    }
};

TEST_F(ChooseTypeSpellTest, AMassBounceOfWhatIsNotTheChosenTypeReachesEveryPlayerAndUndoes)
{
    startGame();
    put(players[0], "Test Elf", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Forest", ZoneNames::TABLE);
    put(players[2], "Test Elf", ZoneNames::TABLE);
    put(players[2], "Test Shifter", ZoneNames::TABLE);
    put(players[2], "Test Bear", ZoneNames::TABLE);
    const int hands[3] = {handSize(players[0]), handSize(players[1]), handSize(players[2])};
    Server_Card *spell = put(players[0], "Test Palisade", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Elf"));
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::TABLE, "Test Bear"), 0) << i;
        EXPECT_EQ(handSize(players[i]), hands[i] + 1) << i;
    }
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Elf"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Elf"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Shifter"), 1) << "a changeling is every creature type";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Forest"), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::TABLE, "Test Bear"), 1) << i;
        EXPECT_EQ(handSize(players[i]), hands[i]) << i;
    }
}

TEST_F(ChooseTypeSpellTest, AMassDestroyReadsTheTypeBothWaysAndUndoes)
{
    startGame();
    put(players[0], "Test Elf", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Elf", ZoneNames::TABLE);
    put(players[2], "Test Shifter", ZoneNames::TABLE);
    put(players[1], "Test Forest", ZoneNames::TABLE);
    Server_Card *cull = put(players[0], "Test Cull", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(cull, "Elf"));
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Elf"), 0);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Elf"), 0);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Shifter"), 0) << "a changeling is every creature type";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Forest"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Elf"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Elf"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Shifter"), 1);

    Server_Card *purge = put(players[0], "Test Purge", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(purge, "Elf"));
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Elf"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Shifter"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Forest"), 1) << "a land is not a creature";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(ChooseTypeSpellTest, AnUndoneChoiceIsForgottenAndAskedAgain)
{
    startGame();
    put(players[0], "Test Elf", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Palisade", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Elf"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(count(players[0], ZoneNames::STACK, "Test Palisade"), 1);
    Server_Card *again = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(again, "Bear"));
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Elf"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(ChooseTypeSpellTest, AMassPumpReadsTheTypeBothWaysAndUndoes)
{
    startGame();
    put(players[0], "Test Elf", ZoneNames::TABLE);
    put(players[1], "Test Elf", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *fear = put(players[0], "Test Fear", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(fear, "Elf"));
    ASSERT_EQ(game->getEotBuffs().size(), 1) << "only the Bear is not an Elf";
    EXPECT_EQ(game->getEotBuffs().first().targetCardId, bear->getId());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

/// The (player, card) pairs the end-of-turn buffs sit on, sorted.
static QList<QPair<int, int>> buffTargets(Server_Game *game)
{
    QList<QPair<int, int>> out;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        out.append({buff.targetPlayerId, buff.targetCardId});
    }
    std::sort(out.begin(), out.end());
    return out;
}

TEST_F(ChooseTypeSpellTest, APositiveMassPumpReachesEveryPlayersMatches)
{
    startGame();
    Server_Card *elf0 = put(players[0], "Test Elf", ZoneNames::TABLE);
    Server_Card *elf1 = put(players[1], "Test Elf", ZoneNames::TABLE);
    Server_Card *elf2 = put(players[2], "Test Elf", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *cheer = put(players[0], "Test Cheer", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(cheer, "Elf"));
    QList<QPair<int, int>> want = {{players[0]->getPlayerId(), elf0->getId()},
                                   {players[1]->getPlayerId(), elf1->getId()},
                                   {players[2]->getPlayerId(), elf2->getId()}};
    std::sort(want.begin(), want.end());
    EXPECT_EQ(buffTargets(game), want) << "every player's Elves, and no Bear";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(ChooseTypeSpellTest, ANegativeMassPumpReachesEveryPlayersNonMatches)
{
    startGame();
    put(players[0], "Test Elf", ZoneNames::TABLE);
    Server_Card *bear0 = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bear1 = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Elf", ZoneNames::TABLE);
    Server_Card *fear = put(players[0], "Test Fear", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(fear, "Elf"));
    QList<QPair<int, int>> want = {{players[0]->getPlayerId(), bear0->getId()},
                                   {players[1]->getPlayerId(), bear1->getId()}};
    std::sort(want.begin(), want.end());
    EXPECT_EQ(buffTargets(game), want) << "both players' Bears, no Elf";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(ChooseTypeSpellTest, TwoMassPumpsInOneGameEachReachEveryPlayer)
{
    startGame();
    Server_Card *elf0 = put(players[0], "Test Elf", ZoneNames::TABLE);
    Server_Card *elf1 = put(players[1], "Test Elf", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *fear = put(players[0], "Test Fear", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(fear, "Elf"));
    ASSERT_EQ(buffTargets(game).size(), 1) << "only the Bear is not an Elf";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_TRUE(game->getEotBuffs().isEmpty());
    Server_Card *cheer = put(players[0], "Test Cheer", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(cheer, "Elf"));
    QList<QPair<int, int>> want = {{players[0]->getPlayerId(), elf0->getId()},
                                   {players[1]->getPlayerId(), elf1->getId()}};
    std::sort(want.begin(), want.end());
    EXPECT_EQ(buffTargets(game), want) << "both players' Elves, not the Bear " << bear->getId();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(ChooseTypeSpellTest, AnAmountCountsThePermanentsOfTheChosenTypeAndUndoes)
{
    startGame();
    put(players[0], "Test Elf", ZoneNames::TABLE);
    put(players[0], "Test Shifter", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Elf", ZoneNames::TABLE);
    const int before = life(players[0]);
    Server_Card *spell = put(players[0], "Test Melody", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Elf"));
    EXPECT_EQ(life(players[0]), before + 4) << "the Elf and the changeling, twice";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(ChooseTypeSpellTest, ARandomTypeOfTheTargetedDeckLeavesOutTheSideboard)
{
    startGame();
    // Every Bear the target has goes to the sideboard: it is not part of the deck, so Bear is not on offer and the
    // lowest draw is the Elf.
    for (const char *zoneName : {ZoneNames::DECK, ZoneNames::HAND}) {
        Server_CardZone *from = players[1]->getZones().value(zoneName);
        Server_CardZone *sideboard = players[1]->getZones().value(ZoneNames::SIDEBOARD);
        for (bool moved = true; moved;) {
            moved = false;
            const QList<Server_Card *> cards = from->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != QLatin1String("Test Bear")) {
                    continue;
                }
                CardToMove move;
                move.set_card_id(
                    from->getName() == ZoneNames::DECK ? i : cards[i]->getId()); // the library is addressed by position
                GameEventStorage ges;
                ASSERT_EQ(players[1]->moveCard(ges, from, {&move}, sideboard, 0, 0), Response::RespOk);
                moved = true;
                break;
            }
        }
    }
    put(players[0], "Test Elf", ZoneNames::TABLE);
    put(players[0], "Test Elf", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    const int before = life(players[0]);
    Server_Card *spell = put(players[0], "Test Jaguar", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before + 4) << "Elf was drawn (two Elves, twice), not the sideboard's Bear";
}

TEST_F(ChooseTypeSpellTest, TheChoiceDoesNotReachALaterSpell)
{
    startGame();
    put(players[0], "Test Elf", ZoneNames::TABLE);
    Server_Card *first = put(players[0], "Test Palisade", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(first, "Elf"));
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *later = put(players[0], "Test Leech", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], later, ges), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(ChooseTypeSpellTest, ALinkThatCannotBeGivenTheTypeIsRefusedBeforeAsking)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    const int before = life(players[0]);
    for (const char *name : {"Test Wipe", "Test Late"}) {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        GameEventStorage ges;
        EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk) << name;
        EXPECT_EQ(pendingId(), 0u) << name << ": nothing is asked for a choice nobody can use";
        EXPECT_FALSE(refusalOf(ges).isEmpty()) << name;
        EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1) << name;
        EXPECT_EQ(life(players[0]), before) << name;
    }
    const auto wipe = server.library.find("Test Wipe");
    EXPECT_TRUE(
        rules::checkSupport(wipe.script->faces.first()).abilities.first().reasons.contains("choose:spell-reader"));
    const auto palisade = server.library.find("Test Palisade");
    EXPECT_TRUE(rules::checkSupport(palisade.script->faces.first()).abilities.first().reasons.isEmpty());
}

TEST_F(ChooseTypeSpellTest, ADigUntilFindsTheChosenTypeAndUndoes)
{
    startGame();
    Server_CardZone *library = players[0]->getZones().value(ZoneNames::DECK);
    const int libraryBefore = library->getCards().size();
    const int hand = handSize(players[0]);
    Server_Card *spell = put(players[0], "Test Delve", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Elf"));
    EXPECT_GE(handSize(players[0]), hand + 1);
    EXPECT_LT(library->getCards().size(), libraryBefore - 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(ChooseTypeSpellTest, ADiscardAllOfTheChosenTypeLeavesTheRestAndUndoes)
{
    startGame();
    put(players[1], "Test Elf", ZoneNames::HAND);
    put(players[1], "Test Elf", ZoneNames::HAND);
    put(players[1], "Test Bear", ZoneNames::HAND);
    const int bears = count(players[1], ZoneNames::HAND, "Test Bear");
    const int elves = count(players[1], ZoneNames::HAND, "Test Elf");
    ASSERT_GE(elves, 2);
    Server_Card *spell = put(players[0], "Test Purgehand", ZoneNames::STACK);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Elf"));
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Elf"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Elf"), elves);
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Bear"), bears);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Elf"), elves);
}

TEST_F(ChooseTypeSpellTest, AnAnimationTakesTheChosenTypeAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Morph", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Elf"));
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_TRUE(game->getEotBuffs().first().addTypes.contains("Elf"));
    EXPECT_EQ(game->getEotBuffs().first().targetCardId, bear->getId());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(ChooseTypeSpellTest, TheRealScriptsOfTheShape)
{
    if (realScript(kRealScripts[0].file).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const auto &real : kRealScripts) {
        const auto found = server.library.find(QString::fromLatin1(real.name));
        ASSERT_TRUE(found) << real.name;
        QStringList reasons;
        for (const auto &ability : rules::checkSupport(found.script->faces.first()).abilities) {
            reasons += ability.reasons;
        }
        EXPECT_EQ(reasons.isEmpty(), real.automated) << real.name << ": " << reasons.join(' ').toStdString();
    }
}

// Coordinated Barrage and Roar of the Crowd count X after the type is chosen (#2083).
TEST_F(ChooseTypeSpellTest, RoarOfTheCrowdDealsDamageCountedByTheChosenType)
{
    if (realScript("r/roar_of_the_crowd.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    put(players[0], "Test Elf", ZoneNames::TABLE);
    put(players[0], "Test Elf", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Elf", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Roar of the Crowd", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    const int before = life(players[1]);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Elf"));
    EXPECT_EQ(life(players[1]), before - 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), before);
}

TEST_F(ChooseTypeSpellTest, CoordinatedBarrageDealsDamageCountedByTheChosenType)
{
    if (realScript("c/coordinated_barrage.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    put(players[0], "Test Elf", ZoneNames::TABLE);
    put(players[1], "Test Elf", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    bear->setAttacking(true);
    Server_Card *spell = put(players[0], "Coordinated Barrage", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Elf"));
    EXPECT_EQ(bear->getDamage(), 1) << "only your own Elf counts";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(ChooseTypeSpellTest, PactOfTheSerpentCountsTheTargetPlayersCreatures)
{
    if (realScript("p/pact_of_the_serpent.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    put(players[0], "Test Elf", ZoneNames::TABLE);
    put(players[1], "Test Elf", ZoneNames::TABLE);
    put(players[1], "Test Elf", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Pact of the Serpent", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    const int before = life(players[1]);
    const int hand = handSize(players[1]);
    ASSERT_NO_FATAL_FAILURE(resolveChoosing(spell, "Elf"));
    EXPECT_EQ(life(players[1]), before - 2);
    EXPECT_EQ(handSize(players[1]), hand + 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), before);
    EXPECT_EQ(handSize(players[1]), hand);
}

} // namespace

// t8-925: `R:Event$ Moved ... ReplaceWith$ <ChooseType | SubAbility$ PutCounter>` (Banner of Kinship).
namespace
{
/// Puts a card in hand and moves it to the battlefield with a client's move, so the enter replacements run.
Server_Card *enter(Server_Player *player, const QString &name)
{
    Server_Card *inHand = nullptr;
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    const QList<Server_Card *> cards = deck->getCards();
    for (int i = 0; i < cards.size() && !inHand; ++i) {
        if (cards[i]->getName() == name) {
            CardToMove one;
            one.set_card_id(i);
            const QList<Server_Card *> before = player->getZones().value(ZoneNames::HAND)->getCards();
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&one}, player->getZones().value(ZoneNames::HAND), 0, 0),
                      Response::RespOk);
            for (Server_Card *card : player->getZones().value(ZoneNames::HAND)->getCards()) {
                inHand = before.contains(card) ? inHand : card;
            }
        }
    }
    if (!inHand) {
        return nullptr;
    }
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(player->getPlayerId());
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->set_target_player_id(player->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_x(0);
    cmd->set_y(0);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    return inHand;
}

int fellowship(Server_Card *card)
{
    return card->getCounter(card->counterIdForType(QStringLiteral("FELLOWSHIP")));
}
} // namespace

TEST_F(ChooseTypeSpellTest, ABannerOfKinshipLineParsesAsAnEnterChoice)
{
    const auto found = server.library.find(QStringLiteral("Test Banner"));
    ASSERT_TRUE(found);
    const rules::CardFace &face = found.script->faces.first();
    const rules::EtbChooseSpec spec = rules::EtbChooseSpec::parse(face);
    EXPECT_TRUE(spec.isReadable()) << spec.unsupported.join(' ').toStdString();
    const rules::FaceSupport support = rules::checkSupport(face);
    EXPECT_FALSE(support.etbVetoed) << support.vetoReasons.join(' ').toStdString();
}

TEST_F(ChooseTypeSpellTest, AFollowUpThatIsNotACounterStaysManual)
{
    const auto found = server.library.find(QStringLiteral("Test Banner Draw"));
    ASSERT_TRUE(found);
    EXPECT_FALSE(rules::EtbChooseSpec::parse(found.script->faces.first()).isReadable());
}

TEST_F(ChooseTypeSpellTest, AChoiceOfAnUnsupportedTypeOrAnotherPlayerStaysManual)
{
    for (const char *name : {"Test Banner Bad Type", "Test Banner Opponent"}) {
        const auto found = server.library.find(QString::fromLatin1(name));
        ASSERT_TRUE(found) << name;
        const rules::CardFace &face = found.script->faces.first();
        EXPECT_FALSE(rules::EtbChooseSpec::parse(face).isReadable()) << name;
        EXPECT_TRUE(rules::checkSupport(face).etbVetoed) << name;
    }
}

TEST_F(ChooseTypeSpellTest, BannerEntersWithACounterForEachCreatureOfTheChosenType)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[0], "Test Elf", ZoneNames::TABLE);
    }
    put(players[0], "Test Goblin", ZoneNames::TABLE);
    put(players[1], "Test Elf", ZoneNames::TABLE); // not yours: not counted
    Server_Card *banner = enter(players[0], "Test Banner");
    ASSERT_NE(banner, nullptr);
    ASSERT_NE(pendingId(), 0u) << "the type is asked for as it enters";
    GameEventStorage ges;
    ASSERT_EQ(choose(QStringLiteral("Elf"), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(banner->getChosenType(), QStringLiteral("Elf"));
    EXPECT_EQ(fellowship(banner), 3);
}

TEST_F(ChooseTypeSpellTest, BannerChoosingATypeNobodyHasGetsNoCounters)
{
    startGame();
    put(players[0], "Test Elf", ZoneNames::TABLE);
    Server_Card *banner = enter(players[0], "Test Banner");
    ASSERT_NE(banner, nullptr);
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage ges;
    ASSERT_EQ(choose(QStringLiteral("Goblin"), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(banner->getChosenType(), QStringLiteral("Goblin"));
    EXPECT_EQ(fellowship(banner), 0);
}

TEST_F(ChooseTypeSpellTest, TheRealBannerOfKinshipIsFullyAutomated)
{
    const QString text = realScript("b/banner_of_kinship.txt");
    if (text.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    server.library.addScript("b/banner_of_kinship.txt", text);
    const auto found = server.library.find(QStringLiteral("Banner of Kinship"));
    ASSERT_TRUE(found);
    const rules::CardFace &face = found.script->faces.first();
    EXPECT_TRUE(rules::EtbChooseSpec::parse(face).isReadable());
    const rules::FaceSupport support = rules::checkSupport(face);
    EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(' ').toStdString();
}
