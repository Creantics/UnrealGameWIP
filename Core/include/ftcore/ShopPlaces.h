#pragma once
// ShopPlaces: one shop per world (row 2.9): where it stands, and the shop screen opened there.
// Each world has one shop at one place on one of its maps. Interact within reach of that place opens the screen. The
// screen lists the world's stock to buy (Shop.h's per-world stock), then each carried item that can be sold, then
// Leave. TargetPrev and TargetNext step the cursor, and Interact deals one of the item under it or, on Leave, closes the
// screen. A deal keeps the screen open, and walking out of reach closes it.
//
// One CSV table, kept beside the story with the links (it names maps and places, so it stays out of the shared data):
//   shop_places:  world,map,x,y,z,yaw
//           world: a world's id (worlds.json); at most one row per world.
//           map:   the map the shop is on.
//           x,y,z: the spot the shopper stands on (m, the map's plan frame, as the links' points); yaw the way the
//                  shopper faces the counter (degrees counter-clockwise from east, plan frame).
// A header line exactly as above, then rows; '#' lines and blank lines skipped; no quoting.
//
//   ftcore::ShopPlaceTable t;
//   if (!ftcore::importShopPlaces(csv, worlds, t, &error)) ...;        // allocates: at load
//   const int i = ftcore::shopPlaceOnMap(t, "World_Grey_X");          // no allocation
//   if (i >= 0 && ftcore::shopPlaceInReach(t.places[i], x, y, z)) screen.open(stock, party.items, items);
//   const ftcore::ShopDeal d = screen.deal(party, items, stock);      // no allocation
//
// Pure, header-only (buy and sell are Shop.h's).

#include "ftcore/MapLinks.h"
#include "ftcore/Shop.h"
#include "ftcore/WorldLayout.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ftcore {

inline constexpr double kShopReach = 2.5; // m across: a shopper this near the place is at the counter
inline constexpr double kShopRise = kMapLinkRise; // m up or down

struct ShopPlace {
    std::string world;
    std::string map;
    double at[3] = {0.0, 0.0, 0.0}; // plan frame, m
    double yaw = 0.0;               // degrees counter-clockwise from east
};

struct ShopPlaceTable {
    std::vector<ShopPlace> places;
    bool empty() const { return places.empty(); }
};

// Reads the table; false, with *why, on a bad header or row, an unknown world or a world's second row (`out` is then
// empty). An empty text is an empty table.
inline bool importShopPlaces(std::string_view csv, const WorldTable& worlds, ShopPlaceTable& out, std::string* why) {
    out = ShopPlaceTable{};
    ShopPlaceTable t;
    const bool ok = maplinks_detail::eachRow(
        csv, "shop_places", "world,map,x,y,z,yaw",
        [&](int, const std::vector<std::string_view>& f) -> std::string {
            if (f.size() != 6) return "expected 6 fields, got " + std::to_string(f.size());
            ShopPlace p;
            if (!maplinks_detail::lowerId(f[0])) return "world: expected a world id";
            const int w = worlds.findWorld(f[0]);
            if (w < 0 || worlds.worlds[static_cast<std::size_t>(w)].id != f[0]) return "world " + std::string(f[0]) + " is not in worlds.json";
            p.world = std::string(f[0]);
            for (const ShopPlace& o : t.places)
                if (o.world == p.world) return "world " + p.world + " has a second shop";
            if (!maplinks_detail::word(f[1])) return "map: expected a map name";
            p.map = std::string(f[1]);
            for (int i = 0; i < 3; ++i) {
                double v = 0.0;
                if (!maplinks_detail::number(f[static_cast<std::size_t>(2 + i)], v) || v < -1e6 || v > 1e6) return "x, y, z: expected numbers";
                p.at[i] = v;
            }
            if (!maplinks_detail::number(f[5], p.yaw) || p.yaw < -360.0 || p.yaw > 360.0) return "yaw: expected degrees in -360..360";
            t.places.push_back(std::move(p));
            return std::string();
        },
        why);
    if (!ok) return false;
    out = std::move(t);
    return true;
}

// The shop on `map`, or -1. No allocation.
inline int shopPlaceOnMap(const ShopPlaceTable& t, std::string_view map) {
    for (std::size_t i = 0; i < t.places.size(); ++i)
        if (t.places[i].map == map) return static_cast<int>(i);
    return -1;
}

// Whether a plan point (m) is at the shop: within kShopReach across and kShopRise up or down. No allocation.
inline bool shopPlaceInReach(const ShopPlace& p, double x, double y, double z) {
    return std::fabs(z - p.at[2]) <= kShopRise && std::hypot(x - p.at[0], y - p.at[1]) <= kShopReach;
}

enum class ShopRowKind : std::uint8_t { Buy, Sell, Leave };

struct ShopRow {
    ShopRowKind kind = ShopRowKind::Leave;
    ItemId id;     // Buy, Sell: the item
    int price = 0; // Buy: its buy price; Sell: its sell price
};

// What one Interact on the screen did.
struct ShopDeal {
    ShopRowKind kind = ShopRowKind::Leave;
    ShopResult result = ShopResult::Ok; // Buy, Sell: Shop.h's result (Ok: one bought or sold)
    ItemId id;
    int price = 0;
    int goldBefore = 0, goldAfter = 0;
    bool closed = false; // Leave, or the screen was not open
};

// The shop screen. Fixed capacity; no allocation.
class ShopScreen {
public:
    static constexpr std::size_t kMaxRows = kMaxShopStock + kMaxInventoryStacks + 1;

    // Opens with the stock to buy and the carried items to sell (those the item table prices); the cursor on the
    // first row. Always opens: Leave is always a row.
    void open(const ShopStock& stock, const Inventory& carried, const ItemTable& items) {
        open_ = true;
        cursor_ = 0;
        refresh(stock, carried, items);
    }
    void close() { open_ = false; }
    bool isOpen() const { return open_; }
    std::size_t count() const { return count_; }
    const ShopRow& row(std::size_t i) const { return rows_[i]; }
    std::size_t cursor() const { return cursor_; }
    // How many rows of a kind.
    std::size_t countOf(ShopRowKind kind) const {
        std::size_t n = 0;
        for (std::size_t i = 0; i < count_; ++i) n += rows_[i].kind == kind ? 1u : 0u;
        return n;
    }

    // Rebuilds the rows (after a deal the sell rows change); the cursor stays on its row index, kept in range.
    void refresh(const ShopStock& stock, const Inventory& carried, const ItemTable& items) {
        count_ = 0;
        for (std::size_t i = 0; i < stock.size(); ++i) {
            const ItemDef* d = items.find(stock[i].view());
            if (!d) continue;
            ShopRow& r = rows_[count_++];
            r.kind = ShopRowKind::Buy;
            r.id = stock[i];
            r.price = d->buyPrice;
        }
        for (const ItemStack& s : carried) {
            const ItemDef* d = items.find(s.id.view());
            if (!d || s.count < 1) continue;
            ShopRow& r = rows_[count_++];
            r.kind = ShopRowKind::Sell;
            r.id = s.id;
            r.price = d->sellPrice;
        }
        ShopRow& leave = rows_[count_++];
        leave = ShopRow{};
        if (cursor_ >= count_) cursor_ = count_ - 1;
    }

    // Steps the cursor one row on (or back), wrapping.
    void step(int dir) {
        if (!open_ || count_ == 0) return;
        cursor_ = dir < 0 ? (cursor_ + count_ - 1) % count_ : (cursor_ + 1) % count_;
    }

    // Moves the cursor to the first row of `kind` for item `id` (empty id: the first row of that kind); false when
    // there is none. For a test run, which stands at the counter and picks without keys.
    bool seek(ShopRowKind kind, std::string_view id) {
        for (std::size_t i = 0; i < count_; ++i)
            if (rows_[i].kind == kind && (id.empty() || rows_[i].id.view() == id)) {
                cursor_ = i;
                return true;
            }
        return false;
    }

    // Deals one of the row under the cursor (or, on Leave, closes). A deal changes `progress` only when its result is
    // Ok, and the rows are rebuilt after it.
    ShopDeal deal(PartyProgress& progress, const ItemTable& items, const ShopStock& stock) {
        ShopDeal d;
        d.goldBefore = d.goldAfter = progress.gold;
        if (!open_ || count_ == 0) {
            d.closed = true;
            return d;
        }
        const ShopRow r = rows_[cursor_];
        d.kind = r.kind;
        d.id = r.id;
        d.price = r.price;
        if (r.kind == ShopRowKind::Leave) {
            open_ = false;
            d.closed = true;
            return d;
        }
        d.result = r.kind == ShopRowKind::Buy ? buy(progress, items, stock, r.id.view(), 1) : sell(progress, items, r.id.view(), 1);
        d.goldAfter = progress.gold;
        refresh(stock, progress.items, items);
        return d;
    }

private:
    ShopRow rows_[kMaxRows] = {};
    std::size_t count_ = 0, cursor_ = 0;
    bool open_ = false;
};

// "ok", "unknown item", ... : Shop.h's results in words, for the log and the screen. Literals.
inline const char* shopResultName(ShopResult r) {
    switch (r) {
        case ShopResult::Ok: return "ok";
        case ShopResult::UnknownItem: return "unknown item";
        case ShopResult::NotStocked: return "not stocked";
        case ShopResult::NotEnoughGold: return "not enough gold";
        case ShopResult::InventoryFull: return "inventory full";
        case ShopResult::NotCarried: return "not carried";
        case ShopResult::InvalidCount: return "invalid count";
    }
    return "?";
}

} // namespace ftcore
