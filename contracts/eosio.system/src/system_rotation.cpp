#include <eosio.system/eosio.system.hpp>

#define TWELVE_HOURS_US 43200000000
#define SIX_HOURS_US 21600000000
#define ONE_HOUR_US 900000000       // debug version
#define SIX_MINUTES_US 360000000    // debug version
#define TWELVE_MINUTES_US 720000000 // debug version
#define TOP_PRODUCERS 21
#define MAX_VOTE_PRODUCERS 30

namespace eosiosystem {
using namespace eosio;

void system_contract::set_bps_rotation(name bpOut, name sbpIn) {
  _grotation.bp_currently_out = bpOut;
  _grotation.sbp_currently_in = sbpIn;
}

void system_contract::update_rotation_time(block_timestamp block_time) {
  _grotation.last_rotation_time = block_time;
  _grotation.next_rotation_time = block_timestamp(
      block_time.to_time_point() + time_point(microseconds(TWELVE_HOURS_US)));
}

void system_contract::update_missed_blocks_per_rotation() {
  auto active_schedule_size =
      std::distance(_gschedule_metrics.producers_metric.begin(),
                    _gschedule_metrics.producers_metric.end());
  uint16_t max_kick_bps = uint16_t(active_schedule_size / 7);

  std::vector<producer_info> prods;

  for (auto &pm : _gschedule_metrics.producers_metric) {
    auto pitr = _producers.find(pm.bp_name.value);
    if (pitr != _producers.end() && pitr->is_active) {
      if (pm.missed_blocks_per_cycle > 0) {
        //  print("\nblock producer: ", name{pm.name}, " missed ",
        //  pm.missed_blocks_per_cycle, " blocks.");
        _producers.modify(pitr, same_payer, [&](auto &p) {
          p.missed_blocks_per_rotation += pm.missed_blocks_per_cycle;
          //   print("\ntotal missed blocks: ", p.missed_blocks_per_rotation);
        });
      }

      if (pitr->missed_blocks_per_rotation > 0)
        prods.emplace_back(*pitr);
    }
  }

  std::sort(prods.begin(), prods.end(), [](const producer_info &p1,
                                           const producer_info &p2) {
    if (p1.missed_blocks_per_rotation != p2.missed_blocks_per_rotation)
      return p1.missed_blocks_per_rotation > p2.missed_blocks_per_rotation;
    else
      return p1.total_votes < p2.total_votes;
  });

  for (auto &prod : prods) {
    auto pitr = _producers.find(prod.owner.value);

    if (crossed_missed_blocks_threshold(pitr->missed_blocks_per_rotation,
                                        uint32_t(active_schedule_size)) &&
        max_kick_bps > 0) {
      _producers.modify(pitr, same_payer, [&](auto &p) {
        p.kick(kick_type::REACHED_TRESHOLD);
      });
      max_kick_bps--;
    } else
      break;
  }
}

void system_contract::restart_missed_blocks_per_rotation(
    std::vector<producer_location_pair> prods) {
  // restart all missed blocks to bps and sbps
  for (size_t i = 0; i < prods.size(); i++) {
    auto bp_name = prods[i].first.producer_name;
    auto pitr = _producers.find(bp_name.value);

    if (pitr != _producers.end()) {
      _producers.modify(pitr, same_payer, [&](auto &p) {
        if (p.times_kicked > 0 && p.missed_blocks_per_rotation == 0) {
          p.times_kicked--;
        }
        p.lifetime_missed_blocks += p.missed_blocks_per_rotation;
        p.missed_blocks_per_rotation = 0;
      });
    }
  }

  // A producer can leave the capped candidate set while still carrying misses
  // from this rotation window. Flush those rows at the boundary as well, so a
  // later return to the schedule cannot combine misses from separate windows.
  // Candidate rows were already cleared above; preserve their strike decay.
  for (auto pitr = _producers.begin(); pitr != _producers.end(); ++pitr) {
    if (pitr->missed_blocks_per_rotation == 0) continue;
    _producers.modify(pitr, same_payer, [&](auto& p) {
      p.lifetime_missed_blocks += p.missed_blocks_per_rotation;
      p.missed_blocks_per_rotation = 0;
    });
  }
}

 bool system_contract::is_in_range(int32_t index, int32_t low_bound, int32_t up_bound) {
     return index >= low_bound && index < up_bound;
   } 

std::vector<producer_location_pair> system_contract::check_rotation_state( std::vector<producer_location_pair> prods, block_timestamp block_time) {
      uint32_t total_active_voted_prods = prods.size(); 
      std::vector<producer_location_pair>::iterator it_bp = prods.end();
      std::vector<producer_location_pair>::iterator it_sbp = prods.end();

      auto clear_rotation = [&]() {
        set_bps_rotation(name(0), name(0));
        it_bp = prods.end();
        it_sbp = prods.end();

        if(total_active_voted_prods <= TOP_PRODUCERS) {
          _grotation.bp_out_index = TOP_PRODUCERS;
          _grotation.sbp_in_index = max_paid_producers+1;
        }
      };

      const bool rotation_due = _grotation.next_rotation_time <= block_time;
      const bool retry_after_keyed_shortage = (_grotation.bp_out_index & rotation_retry_flag) != 0;
      // The retry flag is persisted in the high bit only while the keyed set
      // is short. Remove it before comparing or indexing the saved cursor.
      _grotation.bp_out_index &= ~rotation_retry_flag;
      if (rotation_due || retry_after_keyed_shortage) {

        if (total_active_voted_prods > TOP_PRODUCERS) {
          _grotation.bp_out_index = _grotation.bp_out_index >= TOP_PRODUCERS - 1 ? 0 : _grotation.bp_out_index + 1;
          _grotation.sbp_in_index = _grotation.sbp_in_index >= total_active_voted_prods - 1 ? TOP_PRODUCERS : _grotation.sbp_in_index + 1;

          name bp_name = prods[_grotation.bp_out_index].first.producer_name;
          name sbp_name = prods[_grotation.sbp_in_index].first.producer_name;

          it_bp = prods.begin() + int32_t(_grotation.bp_out_index);
          it_sbp = prods.begin() + int32_t(_grotation.sbp_in_index);

          set_bps_rotation(bp_name, sbp_name);
        } else {
          clear_rotation();
        }

        // A recovery retry rotates immediately, but the missed-block window
        // was already closed at the shortage boundary. Do not close it twice.
        if (rotation_due) {
          update_rotation_time(block_time);
          restart_missed_blocks_per_rotation(prods);
        }
      }
      else {
        if(total_active_voted_prods <= TOP_PRODUCERS) {
          clear_rotation();
        } else if(_grotation.bp_currently_out != name(0) && _grotation.sbp_currently_in != name(0)) {
          auto bp_name = _grotation.bp_currently_out;
          it_bp = std::find_if(prods.begin(), prods.end(), [&bp_name](const producer_location_pair &g) {
            return g.first.producer_name == bp_name; 
          });

          auto sbp_name = _grotation.sbp_currently_in;
          it_sbp = std::find_if(prods.begin(), prods.end(), [&sbp_name](const producer_location_pair &g) {
            return g.first.producer_name == sbp_name; 
          });
          auto _bp_index = std::distance(prods.begin(), it_bp);
          auto _sbp_index = std::distance(prods.begin(), it_sbp);

          if(it_bp == prods.end() || it_sbp == prods.end()) {
              clear_rotation();
          } else if (!is_in_range(_bp_index, 0, TOP_PRODUCERS) || !is_in_range(_sbp_index, TOP_PRODUCERS, max_paid_producers)) {
              clear_rotation();
          }
        }
    }

      std::vector<producer_location_pair>  top_producers;

      //Rotation
      if(it_bp != prods.end() && it_sbp != prods.end()) {
        for ( auto pIt = prods.begin(); pIt != prods.end(); ++pIt) {
          auto i = std::distance(prods.begin(), pIt); 
          // print("\ni-> ", i);
          if(i > TOP_PRODUCERS - 1) break;

          if(pIt->first.producer_name == it_bp->first.producer_name) {
            // print("\nprod sbp added to schedule -> ", name{it_sbp->producer_name});
            top_producers.emplace_back(*it_sbp);
          } else {
            // print("\nprod bp added to schedule -> ", name{pIt->producer_name});
            top_producers.emplace_back(*pIt);
          } 
        }
      } 
      else {
        top_producers = prods;
        if(prods.size() > TOP_PRODUCERS) top_producers.resize(TOP_PRODUCERS);
        else top_producers.resize(prods.size());
      }

  return top_producers;
}
}
