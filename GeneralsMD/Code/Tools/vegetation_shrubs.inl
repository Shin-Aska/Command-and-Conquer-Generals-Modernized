// Standalone vegetation preview only. All sampling is in map cells, even when
// the camera moves to a different inspection site.
namespace Shrubs {
constexpr float tacticalDistance=880.f;

void bakeLeaf(std::vector<Pixel>& pixels) {
    const int start=256*((leafTile/fp::ATLAS_COLUMNS)*AtlasW+leafTile%fp::ATLAS_COLUMNS);
    fp::ShrubArt::bakeLeaf(pixels.data()+start,AtlasW);
}

// Keep the original density only in the foliage comparison's Before pane.
bool originalShrub(int x,int y,const unsigned char* cell) {
    if (fp::whiteGround(cell)) return false;
    const auto flags=cell[fp::BYTE_FLAGS];
    const bool edge=flags&fp::CF_EDGE,foot=flags&fp::CF_CLIFF_FOOT;
    const int trees=cell[fp::BYTE_CANOPY];
    const float chance=cell[fp::BYTE_GRASS]/255.f*(edge ? .45f : .08f)
        +(foot && (cell[fp::BYTE_GRASS] || cell[fp::BYTE_TWIGS]) ? .20f : 0.f)
        +(fp::scrubGround(cell) ? (edge ? .06f : .008f) : 0.f)
        +(fp::hasGround(cell) ? (trees>=3 ? .25f : trees==2 ? .10f : 0.f) : 0.f);
    return randomAt(x,y,fp::SALT_PIECE+fp::PIECE_SHRUB)<chance;
}

// The original game folded the old ground cover into the ground over its last 140 units.
// Reproduce that limit here for the reference only. The new pass has no radial mask.
void foldReference(Mesh& mesh) {
    for (auto& v:mesh.vertices) {
        const float fraction=std::clamp((480.f-hypotf(v.p.x,v.p.y))/140.f,0.f,1.f);
        if (fraction==1) continue;
        v.p.z=lerp(ground(v.p.x,v.p.y)-.65f,v.p.z,fraction);
        v.bend*=fraction;
    }
}

void plant(Mesh& mesh,std::vector<unsigned>& leafStarts,GroundCover::Cell& plot,
           int i,int j,int tx,int ty,bool clearGrass) {
    const auto* cell=plot.bytes;
    if (!cell[fp::BYTE_GRASS] || fp::whiteGround(cell)) return;
    const auto tuft=fp::placeTuft(tx,ty,fp::pieceSlot(fp::PIECE_SHRUB));
    const float x=(i+tuft.fx)*10,y=(j+tuft.fy)*10;
    const auto paint=activeMap ? activeMap->sample(x,y) : MapTerrain::Paint{};
    if (activeMap) {
        if (paint.grass<.48f || paint.style<0) return;
    } else if (pathDistance(x,y)<11) return;
    const float base=ground(x,y);
    float edge=0,rock=0;
    for (int k=0;k<4;++k) {
        const float a=x+(k==0 ? 14 : k==1 ? -14 : 0), b=y+(k==2 ? 14 : k==3 ? -14 : 0);
        if (activeMap) {
            const auto other=activeMap->sample(a,b);
            const auto& name=activeMap->materials[other.material].name;
            edge=std::max(edge,paint.grass-other.grass);
            if (fp::bareByName(name.c_str(),fp::BARE_NONE)==fp::BARE_ROCKY ||
                fp::nameHas(name.c_str(),"cliff")) rock=1;
        } else edge=std::max(edge,smooth((9-pathDistance(a,b))/6));
        rock=std::max(rock,smooth((fabsf(ground(a,b)-base)-4.f)/7.f));
    }
    const fp::ShrubSite site(tx,ty,cell,edge,rock);
    if (site.pick(0)>=site.chance()) return;
    // Both grass panes taper around the same crowns. In the dedicated
    // shrub comparison, neither pane may leave holes in the other's grass.
    if (clearGrass) {
        plot.bushX=x;
        plot.bushY=y;
        plot.radius=site.radius();
    }
    const bool arid=activeMap ? paint.style==Dry : dryness(x,y)>.73f;
    fp::ShrubArt::grow(mesh,mesh,leafStarts,site,Vec{x,y,0},arid,ground);
}
} // namespace Shrubs
