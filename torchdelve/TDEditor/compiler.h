//  ==================================================================
// |                         Torchdelve                               |
// |------------------------------------------------------------------|
// |                   A turn-based dungeon crawler                   |
// |                                                                  |
// | Marco Staginski                                                  |
// |------------------------------------------------------------------|
// | File: compiler.hh                                                |
//  ==================================================================

#ifndef COMPILER_HH
#define COMPILER_HH

#include <map>
#include <vector>
#include <string>
#include "math/vector.h"
#include "renderer/level.h"
#include "../TDClient/field.h"
#include "../TDClient/door.h"

using std::vector;
using std::map;
using std::string;

//! Compiles a .map into a level (the board's models, see data/objecttypes.json), which TDMExport turns into a .tdm
/*! Each piece is a top level node of the level, a copy of its model file
    as an object of a type (Floor, Wall, Door, Monster, ...) with the
    type's properties. The order of the level's top nodes is the model ids
    of the .tdm. */
class Compiler {
public:
  //! Constructor
  /*! takes dimensions of the map
   */
  Compiler(short width, short height);
  //! Destructor
  ~Compiler();
  //! Add a Field to a room
  /*! \param pos the position of the Field to be added
   *  \param id the id of the room
   */
  void addRoom(const ::CGE::Vector2D& pos, short id);
  //! Sets a wall at a Field
  /*! \param pos the position of the Field
   *  \param d the Direction of the wall
   */
  void setWall(const ::CGE::Vector2D& pos, Direction d);
  //! Returns if there is a wall on a field in a specific direction
  bool isWall(short x, short y, Direction dir) const;
  //! Returns if there is a door on a field
  bool isDoor(short x, short y, Direction dir) const;
  //! Set a Door
  /*! \param pos the position of the Field where the door should be
   *  \param d the Direction of the Door
   *  \param isSecret if the Door is a secret Door
   */
  void setDoor(const ::CGE::Vector2D& pos, Direction d, short idx);
  //! Add a hero starting position to the map
  void addStartPos(const ::CGE::Vector2D& pos);
  //! Writes the level (a JSON level file) next to the map file given by filename; false if it can't
  bool write(string filename);

	//! Add a monster
	/*! \param pos the position of the monster
	 *  \param monster the monster type
	 */
  void addMonster(const ::CGE::Vector2D& pos, char monster[3]);
	
	//! Add a furniture
	/*! \param pos the position of the furniture
	 *  \param furniture the furniture type
	 */
  void addFurniture(const ::CGE::Vector2D& pos, char furniture[3]);
	
  //! Add an overlay
	/*! \param pos the position of the overlay
	 *  \param overlay the overlay type
	 */
  void addOverlay(const ::CGE::Vector2D& pos, char overlay[3]);
	
	//! read in monster types
	void init();

  //! Add a script
  void addScript(char ident, const ::CGE::Vector2D& pos);

  //! Set the current (ascii) map
  void setMap(char** map) {map_ = map;}

  CGE::Level& getLevel() { return level_; }
private:
  //! adds a copy of a model file (an asset of the client's folder) as an object of a type; nullptr if it can't be loaded
  CGE::SceneNode* addPiece(const std::string& model, const std::string& type, const CGE::Matrix& trafo);
  //! the level's material of a room's floor: the ground's with the room's texture (textures/world/room<id>.jpg)
  CGE::Material* roomMaterial(short id);
  /*! get the info which side has to be longer
    \result 0 nothing is longer
            1 left is longer
            2 right is longer
            3 left and right is longer
  */
  short getLengthInfo(const Vector2D& pos, Direction d, CGE::Matrix* mat = NULL);
  /* calculates transformation */
  CGE::Matrix calcTrafo(Vector2D pos, int width, int height, char* type);
  //! the level
  CGE::Level level_;
  //! the hero starting positions
  vector< ::CGE::Vector2D > starts_;
  //! the doors in the map
  vector<Door> doors_;
	
	struct monsterPos{
		char monster[3];
    ::CGE::Vector2D pos;
	};

	struct furniturePos{
		char furniture[3];
    ::CGE::Vector2D pos;
	};

  struct overlayPos{
    char overlay[3];
    ::CGE::Vector2D pos;
  };

  struct scriptPos{
    char script[2];
    ::CGE::Vector2D pos;
  };

  struct Tile{
    short id;
    ::CGE::Vector3D translation;
    float rotation;
  };

  //! the overlays
  vector<overlayPos> overlays_;

  //! the scripts
  vector<scriptPos> scripts_;

  //! the tiles
  vector<Tile> tiles_;

  //! the ascii map
  char** map_;

  //! the width
  short width_;

  //! the height
  short height_;
};

#endif
