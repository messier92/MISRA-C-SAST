// MISRA C++:2008 Rule 11-0-1
// Member data in non- POD class types shall be private

// If classes have data members that are publicly accessible, other classes and
// functions might interact with the class data members directly. Any change in
// the class might require updating the clients that use the class. If a class
// is not a plain-old-data (POD) type, restricting access to its data members
// enables encapsulation of the class. In such an encapsulated class, the
// implementation details of the class are opaque to the clients that use it.
// The class retains control over its implementation and can be maintained
// independently without impacting the clients that use the class.

// The checker flags nonprivate data members in classes that are not POD types.
// The checker space uses the same definition of POD classes as the standard.

class nonPOD {
  nonPOD() {
    //...
  }
  ~nonPOD() {
    //...
  }

public:
  int getX();
  int setX(int &);
  int getY();
  int setY(int &);
  int getZ();
  int setZ(int &);
  int x; // Noncompliant
protected:
  int y; // Noncompliant
private:
  int z;
};