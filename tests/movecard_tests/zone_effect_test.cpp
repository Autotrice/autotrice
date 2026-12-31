// Grouped test: the suite main defines `RNG_Abstract *rng = nullptr;`, so it is not redefined here.
/** @file zone_effect_test.cpp
 *  @brief Tests for ChangeZone out of a graveyard (ZONE-S2) and the battlefield-origin moves that share the family.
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
#include <QRegularExpression>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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

const char *kRaise = "Name:Test Raise\nManaCost:1 B\nTypes:Sorcery\n"
                     "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature | TgtPrompt$ x\n";
// T8-442: the SVar picks hand or battlefield for a targeted return (Zuko's Conviction shape).
const char *kRaiseAlt =
    "Name:Test Raise Alt\nManaCost:1 B\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | DestinationAlternative$ Battlefield | "
    "DestAltSVar$ MANDATORY X | ValidTgts$ Creature | Tapped$ True\n"
    "SVar:X:Count$Valid Creature.YouCtrl\n";
// T8-442: the Emeria Shepherd shape: the triggering land picks hand or battlefield, and the mover may decline.
const char *kShepherd =
    "Name:Test Shepherd\nManaCost:5 W W\nTypes:Creature Angel\nPT:4/4\n"
    "T:Mode$ ChangesZone | TriggerZones$ Battlefield | Origin$ Any | Destination$ Battlefield | ValidCard$ "
    "Land.YouCtrl | Execute$ TrigChangeHand | OptionalDecider$ You\n"
    "SVar:TrigChangeHand:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | DestinationAlternative$ "
    "Battlefield | DestAltSVar$ TriggeredCard$Valid Plains | TgtPrompt$ Select target nonland permanent | "
    "ValidTgts$ Permanent.YouOwn+nonLand\n";
const char *kReanimate = "Name:Test Reanimate\nManaCost:1 B\nTypes:Sorcery\n"
                         "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature\n";
const char *kHate = "Name:Test Hate\nManaCost:B\nTypes:Instant\n"
                    "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Card\n";
const char *kHateZone =
    "Name:Test Hate Zone\nManaCost:B\nTypes:Instant\n"
    "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Card | TgtZone$ Graveyard\n";
const char *kBounceZone =
    "Name:Test Bounce Zone\nManaCost:U\nTypes:Instant\n"
    "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Creature | TgtZone$ Battlefield\n";
const char *kBounce = "Name:Test Bounce\nManaCost:U\nTypes:Instant\n"
                      "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Creature\n";
const char *kCheat =
    "Name:Test Cheat\nManaCost:3 R\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ 1 | "
    "Optional$ You\n";
const char *kCheatAny =
    "Name:Test Cheat Any\nManaCost:3 R\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ Y\n"
    "SVar:Y:Count$ValidHand Creature.YouCtrl\n";
const char *kTop = "Name:Test Top\nManaCost:U\nTypes:Sorcery\n"
                   "A:SP$ ChangeZone | Origin$ Hand | Destination$ Library | ChangeType$ Card | Mandatory$ True\n";
const char *kBottom =
    "Name:Test Bottom\nManaCost:U\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | Origin$ Hand | Destination$ Library | LibraryPosition$ -1 | Mandatory$ True\n";
const char *kDrop = "Name:Test Drop\nManaCost:G\nTypes:Sorcery\n"
                    "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Land | Tapped$ True | "
                    "Mandatory$ True\n";
const char *kFlicker =
    "Name:Test Flicker\nManaCost:2 W\nTypes:Instant\n"
    "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature | RememberChanged$ True | "
    "SubAbility$ DBReturn\n"
    "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
    "SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";
// W13-COUNTERS: the blink's return link enters with counters (a Restoration Angel-with-counters shape).
const char *kFlickerCounters = "Name:Test Flicker Counters\nManaCost:2 W\nTypes:Instant\n"
                               "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature | "
                               "RememberChanged$ True | SubAbility$ DBReturn\n"
                               "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ "
                               "Battlefield | WithCountersType$ P1P1 | WithCountersAmount$ 2 | SubAbility$ "
                               "DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";
// J4d: the same return with Origin$ All (the card may be anywhere), one counter by default.
const char *kFlickerAllCounters = "Name:Test Flicker All Counters\nManaCost:2 W\nTypes:Instant\n"
                                  "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature | "
                                  "RememberChanged$ True | SubAbility$ DBReturn\n"
                                  "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ All | Destination$ "
                                  "Battlefield | WithCountersType$ P1P1 | SubAbility$ "
                                  "DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";
const char *kMillExile = "Name:Test Millexile\nManaCost:U\nTypes:Sorcery\n"
                         "A:SP$ Mill | NumCards$ 2 | Defined$ You | RememberMilled$ True | SubAbility$ DBExile\n"
                         "SVar:DBExile:DB$ ChangeZone | Defined$ Remembered | Origin$ Graveyard | Destination$ Exile | "
                         "SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";
const char *kOrphan = "Name:Test Orphan\nManaCost:U\nTypes:Sorcery\n"
                      "A:SP$ ChangeZone | Defined$ Remembered | Origin$ Graveyard | Destination$ Hand\n";
const char *kGraveTwo =
    "Name:Test Grave Two\nManaCost:2 B\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | Hidden$ True | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature | "
    "ChangeNum$ 2 | SelectPrompt$ Choose up to two creature cards\n";
const char *kGraveForced =
    "Name:Test Grave Forced\nManaCost:B\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | Hidden$ True | Origin$ Graveyard | Destination$ Exile | ChangeType$ Creature | "
    "Mandatory$ True | RememberChanged$ True\n";
const char *kGraveX =
    "Name:Test Grave X\nManaCost:B\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | Hidden$ True | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Creature | "
    "ChangeNum$ X | Tapped$ True\nSVar:X:Number$2\n";
const char *kPickBounce =
    "Name:Test Pick Bounce\nManaCost:U\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | Hidden$ True | Origin$ Battlefield | Destination$ Hand | ChangeType$ Creature.YouCtrl | "
    "SelectPrompt$ Choose a creature you control\n";
const char *kPickForced =
    "Name:Test Pick Forced\nManaCost:U\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | Hidden$ True | Origin$ Battlefield | Destination$ Exile | ChangeType$ Creature.YouCtrl | "
    "Mandatory$ True\n";
// BLINK: the shapes of Forge-syntax scripts (Acrobatic Maneuver, Restoration Angel's return link, Ashen Powder).
const char *kBlink =
    "Name:Test Blink\nManaCost:2 W\nTypes:Instant\n"
    "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | RememberTargets$ True | "
    "SubAbility$ DBReturn\n"
    "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ All | Destination$ Battlefield | "
    "SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";
const char *kSnatch =
    "Name:Test Snatch\nManaCost:2 U\nTypes:Instant\n"
    "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | RememberTargets$ True | "
    "SubAbility$ DBReturn\n"
    "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
    "GainControl$ True | SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";
const char *kSteal = "Name:Test Steal\nManaCost:3 B\nTypes:Sorcery\n"
                     "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | GainControl$ True | ValidTgts$ "
                     "Creature.OppCtrl | "
                     "TgtPrompt$ x\n";
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";
const char *kSlow = "Name:Test Slow\nManaCost:1 G\nTypes:Creature Slug\nPT:1/1\n"
                    "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ETBTapped | "
                    "ReplacementResult$ Updated | Description$ CARDNAME enters tapped.\n"
                    "SVar:ETBTapped:DB$ Tap | Defined$ Self | ETB$ True\n";
const char *kAuraCard = "Name:Test Aura\nManaCost:1 W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                        "A:SP$ Attach | Cost$ 1 W | ValidTgts$ Creature\n";
const char *kWalker = "Name:Test Walker\nManaCost:3 U\nTypes:Legendary Planeswalker Jace\nLoyalty:4\n";
const char *kReanimateAny = "Name:Test Reanimate Any\nManaCost:1 B\nTypes:Sorcery\n"
                            "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Permanent\n";

// CHANGEZONE-V2: Forge-syntax scripts (ability lines as in Forge syntax).
const char *kPersist =
    "Name:Test Sorcery Alpha\nManaCost:1 B\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | ValidTgts$ Creature.nonLegendary+YouOwn | TgtPrompt$ Select target nonlegendary "
    "creature card from your graveyard | Origin$ Graveyard | Destination$ Battlefield | WithCountersType$ M1M1 | "
    "SpellDescription$ Return target nonlegendary creature card from your graveyard to the battlefield with "
    "a -1/-1 counter on it.\n";
const char *kEvilReawakened =
    "Name:Test Sorcery Bravo\nManaCost:4 B\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature.YouOwn | TgtPrompt$ Select "
    "target creature card in your graveyard | WithCountersType$ P1P1 | WithCountersAmount$ 2 | SpellDescription$ "
    "Return "
    "target creature card from your graveyard to the battlefield with two additional +1/+1 counters on it.\n";
const char *kAetherGust =
    "Name:Test Instant Charlie\nManaCost:1 U\nTypes:Instant\n"
    "A:SP$ ChangeZone | ValidTgts$ Card.inZoneStack+Red,Card.inZoneStack+Green,Permanent.Red,Permanent.Green | "
    "TgtZone$ "
    "Battlefield,Stack | TgtPrompt$ Select target spell or permanent that's red or green | AlternativeDecider$ "
    "TargetedOwner | Origin$ Battlefield,Stack | Destination$ Library | DestinationAlternative$ Library | "
    "LibraryPositionAlternative$ -1 | StackDescription$ {c:TargetedOwner} puts {c:Targeted} on the top or bottom of "
    "their "
    "library. | SpellDescription$ Choose target spell or permanent that's red or green. Its owner puts it on the top "
    "or "
    "bottom of their library.\n";

// T8-953: Endless Detour's shape: a spell, a nonland permanent or a graveyard card; its owner picks top or bottom.
const char *kEndlessDetour =
    "Name:Test Instant Detour\nManaCost:2 U\nTypes:Instant\n"
    "A:SP$ ChangeZone | ValidTgts$ Card.inZoneStack,Permanent.nonLand,Card.inZoneGraveyard | TgtZone$ "
    "Battlefield,Stack,Graveyard | AlternativeDecider$ TargetedOwner | Origin$ Battlefield,Stack,Graveyard | "
    "Destination$ Library | DestinationAlternative$ Library | LibraryPositionAlternative$ -1\n";

// CHANGEZONE-V3: Arc Blade (a self-exile with counters) and Deem Inferior (second from the top or the bottom).
const char *kArcBlade =
    "Name:Test Sorcery Delta\nManaCost:2 R R\nTypes:Sorcery\n"
    "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | SubAbility$ DBExile | SpellDescription$ Test Sorcery Delta "
    "deals 2 "
    "damage to target creature. Exile Test Sorcery Delta with three time counters on it.\n"
    "SVar:DBExile:DB$ ChangeZone | Origin$ Stack | Destination$ Exile | WithCountersType$ TIME | WithCountersAmount$ "
    "3\n";
const char *kDeemInferior =
    "Name:Test Instant Echo\nManaCost:3 U\nTypes:Instant\n"
    "A:SP$ ChangeZone | ValidTgts$ Permanent.nonLand | TgtPrompt$ Select target nonland permanent | "
    "AlternativeDecider$ TargetedOwner | Origin$ Battlefield | Destination$ Library | LibraryPosition$ 1 | "
    "DestinationAlternative$ Library | LibraryPositionAlternative$ -1 | SpellDescription$ Its owner puts it second "
    "from the top of their library or on the bottom.\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Raise",
                             "Test Raise Alt",
                             "Test Raise Alt",
                             "Test Shepherd",
                             "Test Reanimate",
                             "Test Hate",
                             "Test Hate Zone",
                             "Test Bounce Zone",
                             "Test Bounce",
                             "Test Aura",
                             "Test Slow",
                             "Test Cheat",
                             "Test Cheat Any",
                             "Test Flicker",
                             "Test Flicker Counters",
                             "Test Flicker All Counters",
                             "Test Blink",
                             "Test Snatch",
                             "Test Steal",
                             "Test Millexile",
                             "Test Orphan",
                             "Test Top",
                             "Test Bottom",
                             "Test Drop",
                             "Test Grave Two",
                             "Test Grave Forced",
                             "Test Grave X",
                             "Test Pick Bounce",
                             "Test Pick Forced",
                             "Test Bear",
                             "Test Bear",
                             "Test Bear",
                             "Test Sorcery Alpha",
                             "Test Sorcery Bravo",
                             "Test Instant Charlie",
                             "Test Instant Detour",
                             "Test Instant Detour",
                             "Test Instant Detour",
                             "Test Sorcery Delta",
                             "Test Instant Echo",
                             "Test Reanimate Any",
                             "Test Walker"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Plains", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ZoneEffectTest : public ::testing::Test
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
        server.library.addScript("raise", kRaise);
        server.library.addScript("raisealt", kRaiseAlt);
        server.library.addScript("shepherd", kShepherd);
        server.library.addScript("plains", "Name:Plains\nTypes:Basic Land Plains\n");
        server.library.addScript("reanimate", kReanimate);
        server.library.addScript("hate", kHate);
        server.library.addScript("hatezone", kHateZone);
        server.library.addScript("bouncezone", kBounceZone);
        server.library.addScript("bounce", kBounce);
        server.library.addScript("cheat", kCheat);
        server.library.addScript("cheatany", kCheatAny);
        server.library.addScript("top", kTop);
        server.library.addScript("bottom", kBottom);
        server.library.addScript("drop", kDrop);
        server.library.addScript("flicker", kFlicker);
        server.library.addScript("flickercounters", kFlickerCounters);
        server.library.addScript("flickerallcounters", kFlickerAllCounters);
        server.library.addScript("millexile", kMillExile);
        server.library.addScript("orphan", kOrphan);
        server.library.addScript("gravetwo", kGraveTwo);
        server.library.addScript("graveforced", kGraveForced);
        server.library.addScript("gravex", kGraveX);
        server.library.addScript("pickbounce", kPickBounce);
        server.library.addScript("pickforced", kPickForced);
        server.library.addScript("blink", kBlink);
        server.library.addScript("snatch", kSnatch);
        server.library.addScript("steal", kSteal);
        server.library.addScript("arcblade", kArcBlade);
        server.library.addScript("deeminferior", kDeemInferior);
        server.library.addScript("bear", kBear);
        server.library.addScript("slow", kSlow);
        server.library.addScript("aura", kAuraCard);
        server.library.addScript("walker", kWalker);
        server.library.addScript("reanimateany", kReanimateAny);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        server.library.addScript("persist", kPersist);
        server.library.addScript("evilreawakened", kEvilReawakened);
        server.library.addScript("aethergust", kAetherGust);
        server.library.addScript("endlessdetour", kEndlessDetour);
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

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Sends everything in the player's hand to exile, so a test controls what the hand holds.
    static void emptyHand(Server_Player *player)
    {
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        while (!hand->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(hand->getCards().first()->getId());
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, hand, {&move}, player->getZones().value(ZoneNames::EXILE), 0, 0),
                      Response::RespOk);
        }
    }

    static Response::ResponseCode resolveWith(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        resolveFromUnder(player, cmd.card_id(), ges);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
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

    /// A client's move of @p card from hand to the battlefield (offers the Entered triggers).
    Response::ResponseCode enter(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        resolveFromUnder(player, command, ges);
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    static Server_Card *offeredTrigger(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        GameEventStorage ges;
        resolveFromUnder(player, cmd.card_id(), ges);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name);
    }

    const rules::CardFace &face(const QString &name) const
    {
        const auto lookup = server.library.find(name);
        EXPECT_TRUE(lookup);
        return lookup.script->faces[lookup.face];
    }
};

static Response::ResponseCode queryTargets(Server_Player *player, const Server_Card *spell, Response_ValidTargets &out)
{
    Command_QueryValidTargets cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    const auto code = player->cmdQueryValidTargets(cmd, rc, ges);
    if (code == Response::RespOk) {
        if (const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension())) {
            out = *re;
        }
    }
    return code;
}

TEST_F(ZoneEffectTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ValidTgts$ Creature")),
              (QStringList{"zone:ChangeZone.Origin.Hand", "zone:ChangeZone.Destination.Battlefield"}));
    EXPECT_FALSE(checkAbilityLink(
                     ScriptAbility::parse(
                         "SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeNum$ 2 | ValidTgts$ Creature"))
                     .isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(
            ScriptAbility::parse("SP$ ChangeZone | Origin$ Graveyard | Destination$ Graveyard | ValidTgts$ Creature"))
            .isEmpty());
}

TEST_F(ZoneEffectTest, RegrowthReturnsAGraveyardCardToHandAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Raise", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().last()->getName(), QStringLiteral("Test Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(ZoneEffectTest, DestAltSVarSendsATargetedReturnToHandOrBattlefieldTapped)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Raise Alt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().last()->getName(), QStringLiteral("Test Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);

    put(players[0], "Test Bear", ZoneNames::TABLE); // X is now 1: the alternative destination
    Server_Card *spell2 = put(players[0], "Test Raise Alt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell2, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell2), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().last()->getTapped());
}

// Emeria Shepherd: a Plains entering offers the battlefield (the mover is asked); any other land returns to hand.
TEST_F(ZoneEffectTest, TriggeredLandPicksTheDestinationAndThePlainsCaseAsksTheMover)
{
    struct Case
    {
        const char *land;
        int answer; // -1: no question expected; 0 = yes, 1 = no
        bool onBattlefield;
    };
    for (const Case &c : {Case{"Plains", 0, true}, Case{"Plains", 1, false}, Case{"Forest", -1, false}}) {
        SCOPED_TRACE(QString("%1 answer %2").arg(c.land).arg(c.answer).toStdString());
        delete game;
        startGame();
        put(players[0], "Test Shepherd", ZoneNames::TABLE);
        Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
        Server_Card *land = put(players[0], c.land, ZoneNames::HAND);
        ASSERT_TRUE(bear && land);
        ASSERT_EQ(enter(players[0], land), Response::RespOk);
        Server_Card *trigger = offeredTrigger(players[0]);
        ASSERT_NE(trigger, nullptr);
        ASSERT_EQ(arrow(players[0], trigger, bear), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolveWith(players[0], trigger, ges), Response::RespOk);
        if (c.answer >= 0) {
            const Event_PromptRequest asked = requestOf(ges);
            ASSERT_EQ(asked.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
            EXPECT_EQ(asked.prompt().responder_player_id(), players[0]->getPlayerId());
            EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1); // nothing moved yet
            GameEventStorage done;
            ASSERT_EQ(answer(players[0], asked.prompt().prompt_id(), {unsigned(c.answer)}, done), Response::RespOk);
        } else {
            EXPECT_EQ(requestOf(ges).prompt().prompt_id(), 0u); // nothing to ask
        }
        EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
        Server_CardZone *where = zone(players[0], c.onBattlefield ? ZoneNames::TABLE : ZoneNames::HAND);
        EXPECT_EQ(where->getCards().isEmpty() ? QString() : where->getCards().last()->getName(),
                  QStringLiteral("Test Bear"));
        // A card put onto the battlefield enters untapped (the script has no Tapped$), and the move undoes.
        if (c.onBattlefield) {
            EXPECT_FALSE(where->getCards().last()->getTapped());
        }
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    }
}

TEST_F(ZoneEffectTest, UndoIsRefusedOnceTheCardHasMoved)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Reanimate", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 1);
    Server_Card *onTable = table->getCards().first();
    // it left the destination: undo refuses
    CardToMove m;
    m.set_card_id(onTable->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, table, {&m}, zone(players[0], ZoneNames::EXILE), 0, 0), Response::RespOk);
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError);
}

TEST_F(ZoneEffectTest, ReanimateEntersTappedWhenTheScriptSaysSo)
{
    startGame();
    Server_Card *slow = put(players[0], "Test Slow", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Reanimate", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, slow), Response::RespOk);
    game->clearTriggerEvents(); // the moves that set the game up
    GameCommand command;        // the whole command: enters replacements apply when the resolve is done
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    resolveFromUnder(players[0], command, ges);
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().first()->getTapped());
}

TEST_F(ZoneEffectTest, GraveyardHateExilesAnOpponentsCard)
{
    startGame();
    Server_Card *bear = put(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Hate", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(zone(players[2], ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[2], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(ZoneEffectTest, BattlefieldOriginStillBouncesAndGraveyardIsNotListedForIt)
{
    startGame();
    Server_Card *onTable = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *inGrave = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *bounce = put(players[0], "Test Bounce", ZoneNames::STACK);
    Response_ValidTargets out;
    ASSERT_EQ(queryTargets(players[0], bounce, out), Response::RespOk);
    ASSERT_EQ(out.legal_cards_size(), 1);
    EXPECT_EQ(out.legal_cards(0).card_id(), onTable->getId());
    Server_Card *raise = put(players[0], "Test Raise", ZoneNames::STACK);
    Response_ValidTargets out2;
    ASSERT_EQ(queryTargets(players[0], raise, out2), Response::RespOk);
    ASSERT_EQ(out2.legal_cards_size(), 1);
    EXPECT_EQ(out2.legal_cards(0).card_id(), inGrave->getId());
    ASSERT_EQ(arrow(players[0], bounce, onTable), Response::RespOk);
    ASSERT_EQ(resolve(players[0], bounce), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 1);
}

TEST_F(ZoneEffectTest, TgtZoneMatchingOriginIsAutomated)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Card | TgtZone$ Graveyard")),
              QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse(
            "DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Creature | TgtZone$ Battlefield")),
        QStringList{});
    // I009-STACK: Stack is now supported alongside Battlefield and Graveyard.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ ChangeZone | Origin$ Stack | Destination$ Hand | ValidTgts$ Card | TgtZone$ Stack")),
              QStringList{});
    // ZONE-EXILE-TARGET: an exiled card can be picked when the origin is exile (the server lists exile targets).
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ ChangeZone | Origin$ Exile | Destination$ Hand | ValidTgts$ Card | TgtZone$ Exile")),
              QStringList{});
    // A target in a zone the link doesn't name as its origin stays manual.
    EXPECT_FALSE(
        checkAbilityLink(
            ScriptAbility::parse(
                "DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Card | TgtZone$ Graveyard"))
            .isEmpty());
}

TEST_F(ZoneEffectTest, TgtZoneGraveyardListsAnyPlayersGraveyardAndExilesTheTarget)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *theirs = put(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *onTable = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Hate Zone", ZoneNames::STACK);
    Response_ValidTargets out;
    ASSERT_EQ(queryTargets(players[0], spell, out), Response::RespOk);
    QSet<int> ids;
    for (int i = 0; i < out.legal_cards_size(); ++i) {
        ids.insert(out.legal_cards(i).card_id());
    }
    EXPECT_EQ(out.legal_cards_size(), 2);
    EXPECT_TRUE(ids.contains(mine->getId()));
    EXPECT_TRUE(ids.contains(theirs->getId()));
    (void)onTable; // a battlefield card is not listed
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(zone(players[2], ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[2], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(ZoneEffectTest, TgtZoneGraveyardTargetThatLeftIsIllegalOnResolve)
{
    startGame();
    Server_Card *bear = put(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Hate Zone", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    // The target leaves the graveyard before the spell resolves: the arrow goes with it, nothing is exiled.
    Server_CardZone *grave = players[2]->getZones().value(ZoneNames::GRAVE);
    Server_CardZone *hand = players[2]->getZones().value(ZoneNames::HAND);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[2]->moveCard(ges, grave, {&move}, hand, 0, 0), Response::RespOk);
    resolve(players[0], spell);
    EXPECT_EQ(zone(players[2], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[2], ZoneNames::HAND)->getCards().size() > 0, true);
}

TEST_F(ZoneEffectTest, TgtZoneBattlefieldBouncesAsBefore)
{
    startGame();
    Server_Card *onTable = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Bounce Zone", ZoneNames::STACK);
    Response_ValidTargets out;
    ASSERT_EQ(queryTargets(players[0], spell, out), Response::RespOk);
    ASSERT_EQ(out.legal_cards_size(), 1);
    EXPECT_EQ(out.legal_cards(0).card_id(), onTable->getId());
}

TEST_F(ZoneEffectTest, HandOriginSupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | "
                                                    "ChangeType$ Creature | ChangeNum$ 1 | Optional$ You")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | Tapped$ True | ChangeType$ Land.YouOwn")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ ChangeZone | Origin$ Hand | Destination$ Library | LibraryPosition$ -1 | Mandatory$ True")),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Hand | Destination$ Library | "
                                                      "ChangeNum$ 2 | Mandatory$ True | Reorder$ True"))
                    .isEmpty());
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(
                                     "DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | Defined$ Remembered"))
                    .isEmpty());
    // #2979: a card picked from the hand may go to the graveyard.
    EXPECT_EQ(checkAbilityLink(
                  ScriptAbility::parse("DB$ ChangeZone | Origin$ Hand | Destination$ Graveyard | ChangeType$ Card")),
              QStringList{});
    // What stays manual.
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Hand | Destination$ Hand | ChangeType$ Card"))
            .isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse(
                             "DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature.cmcLEX"))
            .isEmpty());
    // Q2b made this a pick across two of the caster's own zones, so it is read now.
    EXPECT_TRUE(
        checkAbilityLink(
            ScriptAbility::parse(
                "DB$ ChangeZone | Origin$ Hand,Graveyard | Destination$ Battlefield | ChangeType$ Land | Hidden$ True"))
            .isEmpty());
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(
                                     "DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land"))
                    .isEmpty()); // a search (SEARCH-S3)
    EXPECT_TRUE(
        checkAbilityLink(
            ScriptAbility::parse(
                "DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land | ChangeNum$ 2"))
            .isEmpty()); // ZONE-S3: several cards
}

TEST_F(ZoneEffectTest, CheatPutsThePickedCreatureOntoTheBattlefieldPrivatelyAndUndoes)
{
    startGame();
    emptyHand(players[0]);
    Server_Card *forest = put(players[0], "Forest", ZoneNames::HAND);
    Server_Card *bear1 = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *bear2 = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Cheat", ZoneNames::STACK);
    ASSERT_TRUE(forest && bear1 && bear2 && spell);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().responder_player_id(), players[0]->getPlayerId());
    EXPECT_EQ(full.prompt().min(), 0u); // "may"
    EXPECT_EQ(full.prompt().max(), 1u);
    ASSERT_EQ(full.prompt().options_size(), 2);                      // the forest is not a creature
    EXPECT_EQ(full.prompt().options(0).card().id(), bear2->getId()); // put() adds at the front of the hand
    EXPECT_EQ(full.prompt().options(1).card().id(), bear1->getId());
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // opponents see no hand card
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);

    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {1}, done), Response::RespOk);
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 1);
    EXPECT_EQ(table->getCards().first()->getName(), QStringLiteral("Test Bear"));
    EXPECT_FALSE(table->getCards().first()->getTapped());
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().at(0), bear2);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().at(1), forest);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(table->getCards().size(), 0);
    ASSERT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 3);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().at(1)->getName(), QStringLiteral("Test Bear")); // its slot
}

TEST_F(ZoneEffectTest, HandAmountCountsMatchingHandCardsPicksAnyNumberAndUndoes)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // CHANGEZONE-NUM: ChangeNum$ is a Count$ValidHand amount that looks inside the caster's hand.
    EXPECT_TRUE(
        checkAbilityLink(
            ScriptAbility::parse(
                "DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ Y"),
            false, nullptr)
            .size() > 0); // no SVars: stays manual
    const QMap<QString, QString> svars = {{"Y", "Count$ValidHand Creature.YouCtrl"}};
    EXPECT_TRUE(
        checkAbilityLink(
            ScriptAbility::parse(
                "DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ Y"),
            false, &svars)
            .isEmpty());
    startGame();
    emptyHand(players[0]);
    Server_Card *forest = put(players[0], "Forest", ZoneNames::HAND);
    Server_Card *bear1 = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *bear2 = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Cheat Any", ZoneNames::STACK);
    ASSERT_TRUE(forest && bear1 && bear2 && spell);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().max(), 2u); // two creature cards in hand: any number up to two
    ASSERT_EQ(full.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {0, 1}, done), Response::RespOk);
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    EXPECT_EQ(table->getCards().size(), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(table->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 3);
}

TEST_F(ZoneEffectTest, DecliningThePickMovesNothing)
{
    startGame();
    emptyHand(players[0]);
    put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Cheat", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    const unsigned id = requestOf(ges).prompt().prompt_id();
    ASSERT_NE(id, 0u);
    GameEventStorage done;
    answer(players[0], id, {}, done);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1);
}

TEST_F(ZoneEffectTest, NothingMatchingInTheHandAsksNothing)
{
    startGame();
    emptyHand(players[0]);
    put(players[0], "Forest", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Cheat", ZoneNames::STACK);
    GameEventStorage ges;
    resolveWith(players[0], spell, ges);
    EXPECT_EQ(requestOf(ges).prompt().prompt_id(), 0u);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1);
}

TEST_F(ZoneEffectTest, MandatoryPutOnTopOfLibraryAsksAndUndoes)
{
    startGame();
    emptyHand(players[0]);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *forest = put(players[0], "Forest", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Top", ZoneNames::STACK);
    const int bearId = bear->getId();
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().min(), 1u);
    ASSERT_EQ(full.prompt().options_size(), 2);
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    const int before = int(deck->getCards().size());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(deck->getCards().size(), before + 1);
    EXPECT_EQ(deck->getCards().first()->getName(), QStringLiteral("Test Bear"));
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(deck->getCards().size(), before);
    ASSERT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().at(1)->getName(), QStringLiteral("Test Bear"));
    (void)bearId;
    (void)forest;
}

TEST_F(ZoneEffectTest, PutOnTheBottomOfTheLibrary)
{
    startGame();
    emptyHand(players[0]);
    put(players[0], "Test Bear", ZoneNames::HAND);
    put(players[0], "Forest", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Bottom", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {1}, done), Response::RespOk);
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    EXPECT_EQ(deck->getCards().last()->getName(), QStringLiteral("Test Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_NE(deck->getCards().last()->getName(), QStringLiteral("Test Bear"));
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 2);
}

TEST_F(ZoneEffectTest, AForcedChoiceSkipsThePromptAndEntersTapped)
{
    startGame();
    emptyHand(players[0]);
    put(players[0], "Test Bear", ZoneNames::HAND);
    put(players[0], "Forest", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Drop", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().prompt_id(), 0u); // one land, and it is not optional
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 1);
    EXPECT_EQ(table->getCards().first()->getName(), QStringLiteral("Forest"));
    EXPECT_TRUE(table->getCards().first()->getTapped());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(table->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 2);
}

TEST_F(ZoneEffectTest, AnAnswerAfterTheHandChangedIsRefusedAndMovesNothing)
{
    startGame();
    emptyHand(players[0]);
    put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND); // option 0
    Server_Card *spell = put(players[0], "Test Cheat", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    const unsigned id = requestOf(ges).prompt().prompt_id();
    Server_CardZone *hand = zone(players[0], ZoneNames::HAND);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage manual;
    ASSERT_EQ(players[0]->moveCard(manual, hand, {&move}, zone(players[0], ZoneNames::EXILE), 0, 0), Response::RespOk);
    GameEventStorage done;
    EXPECT_NE(answer(players[0], id, {0}, done), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(hand->getCards().size(), 1);
}

// FLOW-R1: cards remembered across the links of one resolve.
TEST_F(ZoneEffectTest, RememberedSupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(
                  ScriptAbility::parse("DB$ ChangeZone | Defined$ Remembered | Origin$ Graveyard | Destination$ Hand")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Mill | NumCards$ 3 | Defined$ You | RememberMilled$ True")),
              QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse(
            "DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature | RememberChanged$ True")),
        QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | Destination$ Exile")),
              QStringList{});
    // What stays manual: other origins, a pick among the remembered cards, other remembered-reading effects.
    EXPECT_FALSE(checkAbilityLink(
                     ScriptAbility::parse("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Exile"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(
                     ScriptAbility::parse("DB$ ChangeZone | Defined$ Remembered | Origin$ Command | Destination$ Hand"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Hand | "
                                                       "ChangeType$ Enchantment.YouOwn | Hidden$ True"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(
                                      "DB$ Mill | NumCards$ 3 | Defined$ You | RememberMilled$ True | Reveal$ True"))
                     .isEmpty());
}

// W13-COUNTERS: `WithCountersType$` / `WithCountersAmount$` on a remembered or exiled-with return to the battlefield
// (a blink's return link, a Saga's exile-then-return, "return the exiled cards with a counter on them").
TEST_F(ZoneEffectTest, RememberedWithCountersSupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | "
                                                    "Destination$ Battlefield | WithCountersType$ FINALITY")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Defined$ Remembered | Origin$ Graveyard | "
                                                    "Destination$ Battlefield | WithCountersType$ P1P1 | "
                                                    "WithCountersAmount$ 2")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | "
                                                    "Destination$ Battlefield | Transformed$ True | "
                                                    "WithCountersType$ FINALITY")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Defined$ ExiledWith | Origin$ Exile | "
                                                    "Destination$ Battlefield | WithCountersType$ FINALITY")),
              QStringList{});
    // A comma list of counter types places each one.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | "
                                                    "Destination$ Battlefield | WithCountersType$ P1P1,FLYING")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | "
                                                    "Destination$ Battlefield | WithCountersType$ P1P1,DECAYED")),
              QStringList{"param:ChangeZone.WithCounters"});
    // What stays manual: decayed/exalted, a destination other than the battlefield and the hand/graveyard pick shapes
    // (unaffected).
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | "
                                                    "Destination$ Battlefield | WithCountersType$ Decayed")),
              QStringList{"param:ChangeZone.WithCounters"});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | "
                                                       "Destination$ Hand | WithCountersType$ P1P1"))
                     .isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Defined$ Remembered | Origin$ All | "
                                                    "Destination$ Battlefield | WithCountersType$ P1P1")),
              QStringList{}); // J4d: the resolver finds each card's zone
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Defined$ ExiledWith | Origin$ Exile | "
                                                       "Destination$ Graveyard | WithCountersType$ FINALITY"))
                     .isEmpty());
}

TEST_F(ZoneEffectTest, FlickerReturnsTheRememberedCardAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Flicker", ZoneNames::STACK);
    const int table = int(zone(players[1], ZoneNames::TABLE)->getCards().size());
    const int exile = int(zone(players[1], ZoneNames::EXILE)->getCards().size());
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(int(zone(players[1], ZoneNames::EXILE)->getCards().size()), exile);
    EXPECT_EQ(int(zone(players[1], ZoneNames::TABLE)->getCards().size()), table);
    // The returned card has a new id, so the first link's undo points at the id the card has once the second link's
    // move is undone: the whole resolve goes back in reverse order.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(int(zone(players[1], ZoneNames::TABLE)->getCards().size()), table);
    EXPECT_EQ(int(zone(players[1], ZoneNames::EXILE)->getCards().size()), exile);
    EXPECT_EQ(int(zone(players[0], ZoneNames::STACK)->getCards().size()), 1);
    bool bearBack = false;
    for (const Server_Card *c : zone(players[1], ZoneNames::TABLE)->getCards()) {
        bearBack = bearBack || c->getName() == QStringLiteral("Test Bear");
    }
    EXPECT_TRUE(bearBack);
}

// W13-COUNTERS: the blink's return link grants the counters as the remembered card re-enters the battlefield.
TEST_F(ZoneEffectTest, FlickerReturnsTheRememberedCardWithCountersAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Flicker Counters", ZoneNames::STACK);
    const int table = int(zone(players[1], ZoneNames::TABLE)->getCards().size());
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(int(zone(players[1], ZoneNames::TABLE)->getCards().size()), table);
    Server_Card *back = nullptr;
    for (Server_Card *c : zone(players[1], ZoneNames::TABLE)->getCards()) {
        if (c->getName() == QStringLiteral("Test Bear")) {
            back = c;
        }
    }
    ASSERT_TRUE(back);
    EXPECT_EQ(back->getCounter(back->counterIdForType("P1P1")), 2);
    // Counters are state of this battlefield visit: undo puts the card back in exile with none.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(int(zone(players[1], ZoneNames::TABLE)->getCards().size()), table);
    ASSERT_EQ(int(zone(players[0], ZoneNames::STACK)->getCards().size()), 1);
}

// J4d: Origin$ All finds the remembered card wherever it went and still grants the counters.
TEST_F(ZoneEffectTest, FlickerFromAnyOriginReturnsWithCountersAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Flicker All Counters", ZoneNames::STACK);
    const int table = int(zone(players[1], ZoneNames::TABLE)->getCards().size());
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(int(zone(players[1], ZoneNames::TABLE)->getCards().size()), table);
    Server_Card *back = nullptr;
    for (Server_Card *c : zone(players[1], ZoneNames::TABLE)->getCards()) {
        if (c->getName() == QStringLiteral("Test Bear")) {
            back = c;
        }
    }
    ASSERT_TRUE(back);
    EXPECT_EQ(back->getCounter(back->counterIdForType("P1P1")), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(int(zone(players[1], ZoneNames::TABLE)->getCards().size()), table);
    ASSERT_EQ(int(zone(players[0], ZoneNames::STACK)->getCards().size()), 1);
}

TEST_F(ZoneEffectTest, MilledCardsAreRememberedAndExiledByTheNextLink)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Millexile", ZoneNames::STACK);
    const int library = int(zone(players[0], ZoneNames::DECK)->getCards().size());
    const int exile = int(zone(players[0], ZoneNames::EXILE)->getCards().size());
    const int grave = int(zone(players[0], ZoneNames::GRAVE)->getCards().size());
    ASSERT_GE(library, 3);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(int(zone(players[0], ZoneNames::DECK)->getCards().size()), library - 2);
    EXPECT_EQ(int(zone(players[0], ZoneNames::EXILE)->getCards().size()), exile + 2);
    EXPECT_EQ(int(zone(players[0], ZoneNames::GRAVE)->getCards().size()), grave + 1); // only the spell itself
    // Each card moved twice (library, graveyard, exile): undo puts them back in reverse order, library first.
    const QString top = zone(players[0], ZoneNames::DECK)->getCards().first()->getName();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(int(zone(players[0], ZoneNames::EXILE)->getCards().size()), exile);
    EXPECT_EQ(int(zone(players[0], ZoneNames::DECK)->getCards().size()), library);
    EXPECT_EQ(int(zone(players[0], ZoneNames::GRAVE)->getCards().size()), grave);
    EXPECT_NE(zone(players[0], ZoneNames::DECK)->getCards().first()->getName(), top);
}

TEST_F(ZoneEffectTest, ARememberingFromAnotherResolveIsRefused)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    const int hand = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    Server_Card *spell = put(players[0], "Test Orphan", ZoneNames::STACK);
    EXPECT_NE(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), hand);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(ZoneEffectTest, HiddenGraveyardPickSupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Hidden$ True | Origin$ Graveyard | Destination$ "
                                                    "Hand | ChangeType$ Creature | ChangeNum$ 2")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Hidden$ True | Origin$ Graveyard | Destination$ "
                                                    "Battlefield | Tapped$ True | Mandatory$ True | ChangeType$ Land")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Hidden$ True | Origin$ Hand | Destination$ "
                                                    "Battlefield | ChangeType$ Land | ChangeNum$ 2")),
              QStringList{});
    QMap<QString, QString> svars{{"X", "Count$Valid Creature.YouCtrl"}};
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse(
                             "DB$ ChangeZone | Hidden$ True | Origin$ Graveyard | Destination$ Hand | ChangeNum$ X"),
                         false, &svars),
        QStringList{});
    // What stays manual, and why.
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse(
                             "DB$ ChangeZone | Hidden$ True | Origin$ Graveyard | Destination$ Hand | ChangeNum$ X"))
            .contains(QStringLiteral("expr:ChangeZone.ChangeNum")));
    // CHANGEZONE-V6: a Triggered* form passes the link check; checkChain keeps it to chains that have a trigger.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Hidden$ True | Origin$ Graveyard | "
                                                      "Destination$ Hand | DefinedPlayer$ TriggeredPlayer"))
                    .isEmpty());
    EXPECT_TRUE(checkAbilityLink(
                    ScriptAbility::parse(
                        "DB$ ChangeZone | Hidden$ True | Origin$ Graveyard | Destination$ Hand | Chooser$ Opponent"))
                    .isEmpty()); // B2: the opponent chooses
    EXPECT_FALSE(checkAbilityLink(
                     ScriptAbility::parse("DB$ ChangeZone | Hidden$ True | Origin$ Graveyard | Destination$ Graveyard"))
                     .isEmpty());
    // B1: with no ValidTgts$ and no Defined$ the pick is hidden even when Hidden$ is left out.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(
                                     "DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature"))
                    .isEmpty());
}

TEST_F(ZoneEffectTest, HiddenGraveyardPickChoosesUpToTwoAndUndoes)
{
    startGame();
    Server_Card *bearA = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *bearB = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *forest = put(players[0], "Forest", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Grave Two", ZoneNames::STACK);
    ASSERT_NE(bearA, nullptr);
    ASSERT_NE(bearB, nullptr);
    ASSERT_NE(forest, nullptr);
    const int handBefore = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().min(), 0u); // "up to"
    EXPECT_EQ(full.prompt().max(), 2u);
    ASSERT_EQ(full.prompt().options_size(), 2); // the creatures, not the land
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {0, 1}, done), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 2);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 2); // the land and the spell
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);                // one undo unit
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 3);
}

TEST_F(ZoneEffectTest, HiddenGraveyardMandatoryForcedPickAsksNothing)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Grave Forced", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0); // no question
    ASSERT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().first()->getName(), QStringLiteral("Test Bear"));
}

TEST_F(ZoneEffectTest, HiddenGraveyardAmountByExpressionEntersTapped)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Grave X", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().max(), 2u); // X is 2
    ASSERT_EQ(full.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {0, 1}, done), Response::RespOk);
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 2);
    for (const Server_Card *card : table->getCards()) {
        EXPECT_TRUE(card->getTapped());
    }
}

TEST_F(ZoneEffectTest, BattlefieldPickSupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse(
            "SP$ ChangeZone | Hidden$ True | Origin$ Battlefield | Destination$ Hand | ChangeType$ Creature.YouCtrl")),
        QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Hidden$ True | Origin$ Battlefield | Destination$ "
                                              "Exile | Mandatory$ True | ChangeType$ Permanent.Other+YouCtrl")),
        QStringList{});
    // What stays manual: a filter the server can't answer, a chooser nobody can name, no Hidden$.
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Hidden$ True | Origin$ Battlefield | "
                                              "Destination$ Hand | ChangeType$ Creature | Chooser$ Remembered"))
            .isEmpty());
    // B1: no ValidTgts$ and no Defined$ is a hidden pick without Hidden$ too.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(
                                     "DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | ChangeType$ Creature"))
                    .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Hidden$ True | Origin$ Battlefield | "
                                                       "Destination$ Battlefield | ChangeType$ Creature"))
                     .isEmpty());
}

TEST_F(ZoneEffectTest, BattlefieldPickChoosesOwnCreatureAndUndoes)
{
    startGame();
    Server_Card *bearA = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE); // not mine: YouCtrl excludes it
    put(players[0], "Forest", ZoneNames::TABLE);
    ASSERT_NE(bearA, nullptr);
    Server_Card *spell = put(players[0], "Test Pick Bounce", ZoneNames::STACK);
    const int handBefore = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().min(), 0u);
    EXPECT_EQ(full.prompt().max(), 1u);
    ASSERT_EQ(full.prompt().options_size(), 2); // my two creatures
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2); // one bear and the land
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk); // one undo unit
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 3);
}

TEST_F(ZoneEffectTest, BattlefieldPickWithNoMatchMovesNothing)
{
    startGame();
    put(players[0], "Forest", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Pick Bounce", ZoneNames::STACK);
    const int handBefore = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(ZoneEffectTest, BattlefieldPickMandatoryForcedAsksNothing)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Pick Forced", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk) << [&] {
        for (const auto *it : ges.getGameEventList()) {
            if (it->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
                return it->getGameEvent().GetExtension(Event_GameLogNotice::ext).reason();
            }
        }
        return std::string("none");
    }();
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    ASSERT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
}

static int countNamed(Server_Player *p, const char *zoneName, const char *name)
{
    int n = 0;
    for (const Server_Card *c : p->getZones().value(zoneName)->getCards()) {
        n += c->getName() == QString::fromLatin1(name) ? 1 : 0;
    }
    return n;
}

TEST_F(ZoneEffectTest, BlinkSupportCheckOnRealForgeScripts)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // The link shapes of Acrobatic Maneuver, Restoration Angel and Ashen Powder.
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse(
            "DB$ ChangeZone | Defined$ Remembered | Origin$ All | Destination$ Battlefield | SubAbility$ DBDraw")),
        QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse(
            "DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | GainControl$ True")),
        QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | ValidTgts$ Creature.YouCtrl | Origin$ Battlefield | "
                                              "Destination$ Exile | RememberTargets$ True | SubAbility$ DBReturn")),
        QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | "
                                                    "GainControl$ True | TgtPrompt$ x | ValidTgts$ Creature.OppCtrl")),
              QStringList{});
    // Still manual: origin All without a remembered card, a gained control that isn't onto the battlefield, a falsy
    // flag.
    EXPECT_FALSE(checkAbilityLink(
                     ScriptAbility::parse(
                         "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard"))
                     .isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(
            ScriptAbility::parse(
                "DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Hand | GainControl$ True"))
            .isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(
            ScriptAbility::parse(
                "DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | GainControl$ True | ValidTgts$ Creature"))
            .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | "
                                                       "Destination$ Exile | RememberTargets$ False"))
                     .isEmpty());
    // The real scripts, when the Forge card folder is available.
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        return;
    }
    for (const auto &[file, link] : {std::pair{"a/acrobatic_maneuver.txt", "DBReturn"},
                                     std::pair{"r/restoration_angel.txt", "RestorationReturn"}}) {
        QFile f(folder + "/" + file);
        ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << file;
        const QString text = QString::fromUtf8(f.readAll());
        const QRegularExpression re(QStringLiteral("SVar:%1:(.*)").arg(link));
        const auto m = re.match(text);
        ASSERT_TRUE(m.hasMatch()) << file;
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(m.captured(1))), QStringList{}) << file;
    }
}

TEST_F(ZoneEffectTest, BlinkReturnsTheRememberedCardFromAnyZoneAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Blink", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    // It left and came back under its owner's control: nothing in exile, one bear on the owner's battlefield.
    EXPECT_EQ(int(zone(players[1], ZoneNames::EXILE)->getCards().size()), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(int(zone(players[1], ZoneNames::EXILE)->getCards().size()), 0);
    EXPECT_EQ(int(zone(players[0], ZoneNames::STACK)->getCards().size()), 1);
}

TEST_F(ZoneEffectTest, ReturnWithGainControlPutsTheCardUnderTheCastersControlAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Snatch", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(int(zone(players[1], ZoneNames::EXILE)->getCards().size()), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(int(zone(players[1], ZoneNames::EXILE)->getCards().size()), 0);
    EXPECT_EQ(int(zone(players[0], ZoneNames::STACK)->getCards().size()), 1);
}

TEST_F(ZoneEffectTest, GraveyardReanimationUnderTheCastersControlAndUndo)
{
    startGame();
    put(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *theirs = zone(players[2], ZoneNames::GRAVE)->getCards().first();
    Server_Card *spell = put(players[0], "Test Steal", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(int(zone(players[2], ZoneNames::GRAVE)->getCards().size()), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[2], ZoneNames::TABLE, "Test Bear"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(int(zone(players[2], ZoneNames::GRAVE)->getCards().size()), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(int(zone(players[0], ZoneNames::STACK)->getCards().size()), 1);
}

// CHANGEZONE-V2: "return it with N counters on it" (a missing amount is 1) and "its owner puts it on the top or bottom
// of their library".
TEST_F(ZoneEffectTest, ChangeZoneV2SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    for (const char *name : {"Test Sorcery Alpha", "Test Sorcery Bravo", "Test Instant Charlie"}) {
        EXPECT_EQ(checkAbilityLink(face(name).abilities.first()), QStringList{}) << name;
    }
    const QString reanimate = "SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | ";
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(reanimate + "WithCountersType$ P1P1,LIFELINK")).isEmpty());
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(reanimate + "WithCountersType$ Lifelink")).isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(reanimate + "WithCountersType$ Decayed")),
              QStringList{"param:ChangeZone.WithCounters"}); // the server does not run decayed's rules
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse(reanimate + "WithCountersType$ P1P1 | WithCountersAmount$ X")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Battlefield | Destination$ Hand | "
                                                       "ValidTgts$ Creature | WithCountersType$ P1P1"))
                     .isEmpty());
    // CHANGEZONE-V3: Deem Inferior (second from the top) and Arc Blade (self-exile with counters) are resolved.
    for (const char *name : {"Test Instant Echo", "Test Sorcery Delta"}) {
        EXPECT_EQ(checkAbilityLink(face(name).abilities.first()), QStringList{}) << name;
    }
    // Q6c reads LibraryPosition$ N, not only the top and second from the top; a conditional alternative stays manual.
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | ValidTgts$ Permanent.nonLand | AlternativeDecider$ "
                                              "TargetedOwner | Origin$ Battlefield | "
                                              "Destination$ Library | LibraryPosition$ 2 | DestinationAlternative$ "
                                              "Library | LibraryPositionAlternative$ -1"))
            .isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | ValidTgts$ Permanent.nonLand | AlternativeDecider$ "
                                              "TargetedOwner | Origin$ Battlefield | "
                                              "Destination$ Library | LibraryPosition$ 2 | DestinationAlternative$ "
                                              "Library | LibraryPositionAlternative$ -1 | DestAltSVar$ X"))
            .isEmpty());
    const QString exile = "DB$ ChangeZone | Origin$ Stack | Destination$ Exile | ";
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse(exile + "WithCountersType$ TIME | WithCountersAmount$ 3")).isEmpty());
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(exile + "WithCountersType$ TIME")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse(exile + "WithCountersType$ TIME | WithCountersAmount$ X")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(exile + "WithCountersType$ Flying")).isEmpty());
}

TEST_F(ZoneEffectTest, ArcBladeExilesItselfWithThreeTimeCountersAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Sorcery Delta", ZoneNames::STACK);
    ASSERT_TRUE(bear && spell);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    Server_CardZone *exile = zone(players[0], ZoneNames::EXILE);
    ASSERT_EQ(exile->getCards().size(), 1);
    Server_Card *blade = exile->getCards().first();
    EXPECT_EQ(blade->getName(), QStringLiteral("Test Sorcery Delta"));
    EXPECT_EQ(blade->getCounter(blade->counterIdForType("TIME")), 3);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(exile->getCards().size(), 0);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    Server_Card *back = zone(players[0], ZoneNames::STACK)->getCards().first();
    EXPECT_EQ(back->getCounter(back->counterIdForType("TIME")), 0);
}

TEST_F(ZoneEffectTest, DeemInferiorOwnerPutsThePermanentSecondFromTheTopAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Instant Echo", ZoneNames::STACK);
    ASSERT_TRUE(bear && spell);
    QStringList before;
    for (const Server_Card *c : zone(players[1], ZoneNames::DECK)->getCards()) {
        before.append(c->getName());
    }
    ASSERT_GE(before.size(), 3);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    EXPECT_EQ(request.prompt().responder_player_id(), players[1]->getPlayerId());
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], request.prompt().prompt_id(), {0}, done), Response::RespOk);
    const QList<Server_Card *> &deck = zone(players[1], ZoneNames::DECK)->getCards();
    ASSERT_EQ(deck.size(), before.size() + 1);
    EXPECT_EQ(deck.at(1)->getName(), QStringLiteral("Test Bear"));
    EXPECT_EQ(deck.at(0)->getName(), before.at(0));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    ASSERT_EQ(deck.size(), before.size());
    for (int i = 0; i < before.size(); ++i) {
        EXPECT_EQ(deck.at(i)->getName(), before.at(i)) << i; // the library is back in order
    }
}

TEST_F(ZoneEffectTest, DeemInferiorOwnerPutsThePermanentOnTheBottomAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Instant Echo", ZoneNames::STACK);
    ASSERT_TRUE(bear && spell);
    const int library = int(zone(players[1], ZoneNames::DECK)->getCards().size());
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], requestOf(ges).prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().last()->getName(), QStringLiteral("Test Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(int(zone(players[1], ZoneNames::DECK)->getCards().size()), library);
}

TEST_F(ZoneEffectTest, PersistReturnsWithOneMinusCounterAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Sorcery Alpha", ZoneNames::STACK);
    ASSERT_TRUE(bear && spell);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 1);
    Server_Card *back = table->getCards().first();
    EXPECT_EQ(back->getCounter(back->counterIdForType("M1M1")), 1); // no WithCountersAmount$: one counter

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(table->getCards().size(), 0);
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    Server_Card *again = zone(players[0], ZoneNames::GRAVE)->getCards().first();
    EXPECT_EQ(again->getCounter(again->counterIdForType("M1M1")), 0);
}

TEST_F(ZoneEffectTest, EvilReawakenedReturnsWithTwoPlusCountersAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Sorcery Bravo", ZoneNames::STACK);
    ASSERT_TRUE(bear && spell);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 1);
    Server_Card *back = table->getCards().first();
    EXPECT_EQ(back->getCounter(back->counterIdForType("P1P1")), 2);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(table->getCards().size(), 0);
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    Server_Card *again = zone(players[0], ZoneNames::GRAVE)->getCards().first();
    EXPECT_EQ(again->getCounter(again->counterIdForType("P1P1")), 0);
}

TEST_F(ZoneEffectTest, AetherGustOwnerPutsThePermanentOnTheBottomAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Instant Charlie", ZoneNames::STACK);
    ASSERT_TRUE(bear && spell);
    const int library = int(zone(players[1], ZoneNames::DECK)->getCards().size());
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    EXPECT_EQ(request.prompt().responder_player_id(), players[1]->getPlayerId()); // the owner decides
    ASSERT_EQ(request.prompt().options_size(), 2);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1); // nothing moves before the answer

    GameEventStorage done;
    ASSERT_EQ(answer(players[1], request.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0);
    ASSERT_EQ(int(zone(players[1], ZoneNames::DECK)->getCards().size()), library + 1);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().last()->getName(), QStringLiteral("Test Bear"));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().first()->getName(), QStringLiteral("Test Bear"));
    EXPECT_EQ(int(zone(players[1], ZoneNames::DECK)->getCards().size()), library);
}

TEST_F(ZoneEffectTest, AetherGustOwnerPutsTheSpellOnTopAndUndoes)
{
    startGame();
    Server_Card *bearSpell = put(players[1], "Test Bear", ZoneNames::STACK);
    Server_Card *spell = put(players[0], "Test Instant Charlie", ZoneNames::STACK);
    ASSERT_TRUE(bearSpell && spell);
    const int library = int(zone(players[1], ZoneNames::DECK)->getCards().size());
    ASSERT_EQ(arrow(players[0], spell, bearSpell), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    EXPECT_EQ(request.prompt().responder_player_id(), players[1]->getPlayerId());

    GameEventStorage done;
    ASSERT_EQ(answer(players[1], request.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 0);
    ASSERT_EQ(int(zone(players[1], ZoneNames::DECK)->getCards().size()), library + 1);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().first()->getName(), QStringLiteral("Test Bear"));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(int(zone(players[1], ZoneNames::DECK)->getCards().size()), library);
}

// CR 108.3: a spell's owner is not necessarily its controller; the owner is asked where it goes.
TEST_F(ZoneEffectTest, AetherGustAsksTheSpellOwnerNotItsController)
{
    startGame();
    Server_Card *onStack = put(players[0], "Test Bear", ZoneNames::STACK);
    ASSERT_NE(onStack, nullptr);
    // The "Owner: name" line a cross-player move adds (server_abstract_player.cpp noteOwnerAnnotation): the spell
    // is on player 0's stack but owned by player 1.
    GameEventStorage ownerGes;
    players[0]->setCardAttrHelper(
        ownerGes, players[0]->getPlayerId(), ZoneNames::STACK, onStack->getId(), AttrAnnotation,
        QStringLiteral("Owner: %1").arg(QString::fromStdString(players[1]->getUserInfo()->name())));
    Server_Card *spell = put(players[0], "Test Instant Charlie", ZoneNames::STACK);
    ASSERT_TRUE(spell);
    ASSERT_EQ(arrow(players[0], spell, onStack), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    EXPECT_EQ(request.prompt().responder_player_id(), players[1]->getPlayerId())
        << "the owner decides, not the player whose stack it is on";
}

TEST_F(ZoneEffectTest, GraveyardToBattlefieldManualCardEntersAndEmitsPartialNotice)
{
    startGame();
    Server_Card *walker = put(players[0], "Test Walker", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Reanimate Any", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, walker), Response::RespOk);

    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(walker->getId()), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCard(walker->getId()) == nullptr);

    bool foundNotice = false;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
            if (notice.notice_type() == Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
                foundNotice = true;
                EXPECT_EQ(QString::fromStdString(notice.card_name()), QStringLiteral("Test Walker"));
                EXPECT_TRUE(
                    QString::fromStdString(notice.reason()).contains(QStringLiteral("resolve its entry by hand")))
                    << notice.reason();
            }
        }
    }
    EXPECT_TRUE(foundNotice);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
}

// T8-953: Endless Detour on a spell, a nonland permanent and a graveyard card: the OWNER picks top or bottom.
TEST_F(ZoneEffectTest, EndlessDetourOwnerPlacesEachKindOfTarget)
{
    startGame();
    struct Case
    {
        const char *from;
        unsigned answer;
    };
    for (const Case &c : {Case{ZoneNames::STACK, 0}, Case{ZoneNames::TABLE, 1}, Case{ZoneNames::GRAVE, 1}}) {
        Server_Card *victim = put(players[1], "Test Bear", c.from);
        Server_Card *spell = put(players[0], "Test Instant Detour", ZoneNames::STACK);
        ASSERT_TRUE(victim && spell);
        const int library = int(zone(players[1], ZoneNames::DECK)->getCards().size());
        ASSERT_EQ(arrow(players[0], spell, victim), Response::RespOk) << c.from;
        GameEventStorage ges;
        ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk) << c.from;
        const Event_PromptRequest request = requestOf(ges);
        EXPECT_EQ(request.prompt().responder_player_id(), players[1]->getPlayerId()) << c.from;
        EXPECT_EQ(zone(players[1], c.from)->getCards().size(), 1) << "nothing moves before the answer";
        GameEventStorage done;
        ASSERT_EQ(answer(players[1], request.prompt().prompt_id(), {c.answer}, done), Response::RespOk) << c.from;
        EXPECT_EQ(zone(players[1], c.from)->getCards().size(), 0) << c.from;
        ASSERT_EQ(int(zone(players[1], ZoneNames::DECK)->getCards().size()), library + 1) << c.from;
        const QList<Server_Card *> deck = zone(players[1], ZoneNames::DECK)->getCards();
        EXPECT_EQ((c.answer == 0 ? deck.first() : deck.last())->getName(), QStringLiteral("Test Bear")) << c.from;

        ASSERT_EQ(undoResolve(players[0]), Response::RespOk) << c.from;
        EXPECT_EQ(zone(players[1], c.from)->getCards().size(), 1) << c.from;
        EXPECT_EQ(int(zone(players[1], ZoneNames::DECK)->getCards().size()), library) << c.from;
        // clear for the next round
        for (Server_Player *p : {players[0], players[1]}) {
            for (const char *z : {ZoneNames::STACK, ZoneNames::TABLE, ZoneNames::GRAVE}) {
                Server_CardZone *from = zone(p, z);
                while (!from->getCards().isEmpty()) {
                    CardToMove move;
                    move.set_card_id(from->getCards().first()->getId());
                    GameEventStorage clear;
                    p->moveCard(clear, from, {&move}, zone(p, ZoneNames::EXILE), 0, 0);
                }
            }
        }
    }
}

TEST_F(ZoneEffectTest, EndlessDetourRefusesALandPermanent)
{
    startGame();
    Server_Card *forest = put(players[1], "Forest", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Instant Detour", ZoneNames::STACK);
    ASSERT_TRUE(forest && spell);
    arrow(players[0], spell, forest);
    GameEventStorage ges;
    resolveWith(players[0], spell, ges);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().last()->getName() == QStringLiteral("Forest"), false);
}

TEST_F(ZoneEffectTest, EndlessDetourSupportCheckNoLongerReportsTheGraveyardOrigin)
{
    using rules::ScriptAbility;
    const QStringList reasons = rules::checkAbilityLink(ScriptAbility::parse(
        "SP$ ChangeZone | ValidTgts$ Card.inZoneStack,Permanent.nonLand,Card.inZoneGraveyard | TgtZone$ "
        "Battlefield,Stack,Graveyard | AlternativeDecider$ TargetedOwner | Origin$ Battlefield,Stack,Graveyard | "
        "Destination$ Library | DestinationAlternative$ Library | LibraryPositionAlternative$ -1"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

} // namespace
