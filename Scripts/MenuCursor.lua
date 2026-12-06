MenuCursor = {}

function MenuCursor:Create()
    self.index = Property.Create(DatumType.Integer,0)
end

function MenuCursor:Tick(deltaTime)
    local x, y = Input.GetTouchPositionNormalized(self.index)
    self:SetOffset(x*480*2, y*360*2)

    if Input.IsTouchDown(self.index) then
        self:SetOpacityFloat(1.0)
    else
        self:SetOpacityFloat(0.0)
    end
    
end