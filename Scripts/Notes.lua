
Notes = {}

function Notes:Create()
    ---@type Node3D
    self.NotePrefab = Property.Create(DatumType.Node,nil)
    ---@type Material
    self.LeftNote = LoadAsset("M_NoteLeft")
    ---@type Material
    self.RightNote = LoadAsset("M_NoteRight")

    self:ConnectSignal("SpawnNote",self,self.Spawn)
end

function Notes:Tick(deltaTime)
end

---@param direction number
---@param color number
---@param position Vector
---@param distance number
---@param speed number
---@return nil
function Notes:Spawn(direction, color, position, distance, speed)
    Log.Debug("Spawned Note")
    if position.x > 3 or position.y > 2 or position.x < 0 or position.y < 0 then
        Log.Warning("Position Out Of Bounds")
    end
    ---@type Mesh3D
    local note = self:CreateChildClone(self.NotePrefab:FindChild("Note",false),true)
    if direction == 8 then
        note:FindChild("Arrow",false):SetVisible(false)
        note:FindChild("Hitbox",false):SetExtents(Vec(0.8,0.8,1))
        
    else
        note:FindChild("Dot",false):SetVisible(false)
    end

    note:SetMaterialOverride(color == 1 and self.RightNote or self.LeftNote)
end