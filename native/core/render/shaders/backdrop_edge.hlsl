// Only off-monitor strips are shaded. Top/bottom rows include the corners.
// Left/right columns are sampled only between those rows.
cbuffer EdgeParams : register(b0)
{
    int2 Origin;
    int2 Extent;
};
Texture2D EdgeRows : register(t0);
Texture2D EdgeColumns : register(t1);

float4 PS(float4 position : SV_Position) : SV_Target
{
    int2 pixel = int2(position.xy) + Origin;
    if (pixel.y < 0 || pixel.y >= Extent.y)
        return EdgeRows.Load(int3(clamp(pixel.x, 0, Extent.x - 1), pixel.y < 0 ? 0 : 1, 0));
    return EdgeColumns.Load(int3(pixel.x < 0 ? 0 : 1, pixel.y, 0));
}
