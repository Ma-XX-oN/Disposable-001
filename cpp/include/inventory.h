// inventory.h: the Inventory, the dependency the Catalogue lends books through.
#pragma once

#include <map>
#include <stdexcept>
#include <string>

/** Thrown by Inventory::add when the number of copies isn't positive. */
class BadCount : public std::runtime_error {
public:
  /** @param copies the rejected number of copies; what() is "bad count <copies>". */
  explicit BadCount(int copies);
};

/** The copies of each title on the shelf. */
class Inventory {
public:
  /** An inventory with no titles. */
  Inventory();

  /**
   * Puts copies of a title on the shelf.
   * @param title the book's title.
   * @param copies how many copies; BadCount unless positive.
   */
  void add(const std::string& title, int copies);

  /**
   * @param title the book's title.
   * @returns the copies of the title on the shelf, 0 for an unknown title.
   */
  int available(const std::string& title) const;

  /**
   * Takes one copy of a title off the shelf.
   * @param title the book's title.
   * @returns whether there was a copy to take.
   */
  bool take(const std::string& title);

  /**
   * Puts one copy of a title back on the shelf.
   * @param title the book's title.
   */
  void put_back(const std::string& title);

  /**
   * Removes a title and all its copies.
   * @param title the book's title.
   */
  void remove(const std::string& title);

private:
  /** Copies on the shelf, by title. */
  std::map<std::string, int> copies_;
};
