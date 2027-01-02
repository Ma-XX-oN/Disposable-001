// catalogue.h: the Catalogue, the API under test, which lends books through an Inventory.
#pragma once

#include <stdexcept>
#include <string>

#include "inventory.h"

/** Thrown by Catalogue::lend when no copy of the title is on the shelf. */
class NotAvailable : public std::runtime_error {
public:
  /** @param title the title asked for; what() is "no copy of <title>". */
  explicit NotAvailable(const std::string& title);
};

/** A copy of a book lent to a reader. */
class Loan {
public:
  /**
   * @param title the book's title.
   * @param reader who borrowed it.
   */
  Loan(const std::string& title, const std::string& reader);

  /** @returns the book's title. */
  std::string title() const;

  /** @returns who borrowed the book. */
  std::string reader() const;

private:
  /** The book's title. */
  std::string title_;
  /** Who borrowed it. */
  std::string reader_;
};

/** A library catalogue, lending the books its Inventory holds. */
class Catalogue {
public:
  /** A catalogue with an empty inventory. */
  Catalogue();

  /**
   * Stocks copies of a title.
   * @param title the book's title.
   * @param copies how many copies; the Inventory's BadCount unless positive.
   */
  void stock(const std::string& title, int copies);

  /**
   * Lends a copy of a title.
   * @param title the book's title.
   * @param reader who borrows it.
   * @returns the loan; NotAvailable when no copy is on the shelf.
   */
  Loan lend(const std::string& title, const std::string& reader);

  /**
   * @param title the book's title.
   * @returns the copies of the title on the shelf.
   */
  int on_shelf(const std::string& title) const;

  /**
   * Takes a lent copy back.
   * @param loan the loan lend() made.
   */
  void give_back(const Loan& loan);

  /**
   * Withdraws a title from the catalogue.
   * @param title the book's title.
   * @returns how many copies were on the shelf.
   */
  int withdraw(const std::string& title);

private:
  /** The copies on the shelf. */
  Inventory inv_;
};
