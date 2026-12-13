
Notes = {}

function Notes:Create()
    ---@type Node
    self.NotePrefab = Property.Create(DatumType.Node,nil)
    ---@type Asset
    self.LeftNote = LoadAsset("M_NoteLeft")
    ---@type Asset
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
    ---@type Node
    local note = self:CreateChildClone(self.NotePrefab:FindChild("Note",false),true)
    if direction == 8 then
        note:FindChild("Arrow",false):SetVisible(false)
        note:FindChild("Hitbox",false):SetExtents(Vec(0.8,0.8,1))
        
    else
        note:FindChild("Dot",false):SetVisible(false)
    end
end