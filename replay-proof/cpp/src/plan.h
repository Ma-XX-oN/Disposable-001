// Plan: an API under test on a Geo (stage 3d-1a).

#pragma once

#include "geo.h"

/** Uses a Geo's values, shapes, tokens and leases. */
class Plan {
 public:
  /** @param geo The Geo it uses. */
  explicit Plan(const Geo& geo);

  /** @return The origin's norm². */
  double reach() const;
  /** @return The triple's sum. */
  long long total() const;
  /** @return A new shape's sides times 10, plus its id. */
  int label() const;
  /** @return The borrowed shape's sides. */
  int borrowed() const;
  /**
   * @return 100 times the Tokens spend() destroys beyond those spend_plain()
   * destroys, plus the id: 7 when a hook adds or removes no Token.
   */
  long long spent() const;
  /**
   * @return 1000 times the Leases rent() copies beyond those rent_plain()
   * copies, 100 times those it destroys beyond, plus the id: 5 when a hook
   * adds or removes no Lease.
   */
  long long rented() const;

 private:
  const Geo& geo_;
};
