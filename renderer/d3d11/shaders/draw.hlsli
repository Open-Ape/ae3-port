struct Corner {
    float4 position : SV_Position;
    float4 colour : COLOUR0;
    nointerpolation uint4 flat_colour : COLOUR1; // of the first corner: the indices are turned so that it is the GS's last
    float3 texture_place : TEXTURE;
    float fog : FOG;
};
